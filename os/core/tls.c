// TLS 1.3 (RFC 8446), the client's side: X25519 and ChaCha20-Poly1305 only, which nearly every
// server knows. Anything else is refused. Certificates may be signed with ECDSA or RSA.
#include "tls.h"
#include "cipher.h"
#include "crypto.h"
#include "plat.h"

extern const uint8_t roots[]; // roots.bin: see tools-src/roots.py

#define memcpy __builtin_memcpy
#define memset __builtin_memset

enum { LINES = 2, RECORD = 5 + 16384 + 256, MESSAGE = 32768, PIECE = 1024, CHAIN = 6 };
enum { CLOSED, CALLING, HELLO, REST, READY, OVER, BAD };
enum { CLIENT_HELLO = 1, SERVER_HELLO = 2, TICKET = 4, EXTENSIONS = 8, CERTIFICATE = 11, VERIFY = 15, FINISHED = 20, KEY_UPDATE = 24 };
enum { R_CIPHER = 20, R_ALERT = 21, R_HANDSHAKE = 22, R_DATA = 23 };

typedef struct { uint8_t secret[32], key[32], iv[12]; uint64_t n; } Way; // one direction
typedef struct {
    const uint8_t *signed_part, *issuer, *subject, *key, *sig; // point into the message
    uint32_t signed_n, issuer_n, subject_n;
    int size, hash, rsa, sig_n, is_ca, path, for_us; // size of its key: 32 and 48 are curves, more is RSA. rsa: how it was signed
} Cert;
typedef struct {
    int state, call, expect, checking, certs, locked;
    const char *why;
    char name[128];
    uint8_t mine[32], master[32];
    Way in, out;
    Sha256 said; // everything both sides said so far
    Cert cert[CHAIN];
    uint8_t leaf[512];
    int leaf_size;
    uint32_t have, msg_n, data_at, data_n, send_at, send_n;
    uint8_t rec[RECORD], msg[MESSAGE], send[PIECE + 512];
} Tls;
static Tls lines[LINES];

static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t get24(const uint8_t *p) { return (uint32_t)p[0] << 16 | get16(p + 1); }
static uint8_t *put16(uint8_t *p, uint32_t v) { return p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v, p + 2; }

static void bad(Tls *t, const char *why) {
    if (t->state == BAD) return;
    t->state = BAD, t->why = why;
    char s[200] = "tls: ";
    int n = 5;
    for (const char *p = t->name; *p; p++) s[n++] = *p;
    s[n++] = ':', s[n++] = ' ';
    while (*why && n < 199) s[n++] = *why++;
    s[n] = 0;
    plat_log(s);
}

// ---- keys ----------------------------------------------------------------

static void derive(const uint8_t *secret, const char *label, const uint8_t *context, uint32_t context_n, uint8_t *out, uint32_t n) {
    uint8_t b[128], full[32], *p = put16(b, n), *len = p++;
    for (const char *s = "tls13 "; *s; s++) *p++ = (uint8_t)*s;
    while (*label) *p++ = (uint8_t)*label++;
    *len = (uint8_t)(p - len - 1), *p++ = (uint8_t)context_n;
    memcpy(p, context, context_n);
    p += context_n, *p++ = 1;
    hmac_sha256(secret, 32, b, (uint32_t)(p - b), full);
    memcpy(out, full, n);
}

static void set_way(Way *w, const uint8_t *secret) {
    uint8_t s[32];
    memcpy(s, secret, 32), memcpy(w->secret, s, 32);
    derive(s, "key", 0, 0, w->key, 32), derive(s, "iv", 0, 0, w->iv, 12);
    w->n = 0;
}

static void so_far(const Tls *t, uint8_t out[32]) {
    Sha256 s = t->said;
    sha256_end(&s, out);
}

static void step_secret(uint8_t *secret, const uint8_t *more) { // on to the next stage of the key schedule
    uint8_t none[32], d[32];
    sha256("", 0, none);
    derive(secret, "derived", none, 32, d, 32);
    hmac_sha256(d, 32, more, 32, secret);
}

// ---- records -------------------------------------------------------------

static int flush(Tls *t) { // 1 if everything is on its way
    if (t->send_at < t->send_n) t->send_at += (uint32_t)plat_write(t->call, t->send + t->send_at, (int)(t->send_n - t->send_at));
    if (t->send_at == t->send_n) t->send_at = t->send_n = 0;
    return !t->send_n;
}

static void nonce(Way *w, uint8_t out[12]) {
    memcpy(out, w->iv, 12);
    for (int i = 0; i < 8; i++) out[11 - i] ^= (uint8_t)(w->n >> 8 * i);
    w->n++;
}

static void record(Tls *t, int kind, const uint8_t *p, uint32_t n, int locked) { // adds one to what waits to be sent
    uint8_t *h = t->send + t->send_n, iv[12];
    h[0] = (uint8_t)(locked ? R_DATA : kind), h[1] = 3, h[2] = kind == R_HANDSHAKE && !locked ? 1 : 3;
    memcpy(h + 5, p, n);
    if (locked) {
        h[5 + n++] = (uint8_t)kind;
        put16(h + 3, n + 16);
        nonce(&t->out, iv);
        seal(t->out.key, iv, h, 5, h + 5, n, h + 5 + n);
        n += 16;
    } else put16(h + 3, n);
    t->send_n += 5 + n;
}

static void say_hello(Tls *t) {
    uint8_t m[400], share[32], *p = m + 4, *all, *part;
    uint32_t n = 0;
    while (t->name[n]) n++;
    plat_random(t->mine, 32);
    x25519(share, t->mine, 0);
    memset(m, 0, sizeof m);
    p = put16(p, 0x0303);
    plat_random(p, 32), p += 32;
    *p++ = 32, plat_random(p, 32), p += 32;
    p = put16(p, 2), p = put16(p, 0x1303);          // ChaCha20-Poly1305 with SHA-256
    *p++ = 1, *p++ = 0;
    all = p, p += 2;
    p = put16(p, 0), p = put16(p, n + 5), p = put16(p, n + 3), *p++ = 0, p = put16(p, n); // who we want to talk to
    memcpy(p, t->name, n), p += n;
    p = put16(p, 43), p = put16(p, 3), *p++ = 2, p = put16(p, 0x0304);                    // TLS 1.3
    p = put16(p, 10), p = put16(p, 4), p = put16(p, 2), p = put16(p, 29);                 // X25519
    p = put16(p, 13), p = put16(p, 16), p = put16(p, 14), p = put16(p, 0x0403), p = put16(p, 0x0503); // ECDSA, RSA
    p = put16(p, 0x0804), p = put16(p, 0x0805), p = put16(p, 0x0401), p = put16(p, 0x0501), p = put16(p, 0x0601);
    p = put16(p, 16), p = put16(p, 11), p = put16(p, 9), *p++ = 8, memcpy(p, "http/1.1", 8), p += 8;
    p = put16(p, 51), p = put16(p, 38), p = put16(p, 36), p = put16(p, 29), p = put16(p, 32);
    memcpy(p, share, 32), p += 32;
    put16(all, (uint32_t)(p - all - 2));
    part = m, part[0] = CLIENT_HELLO, put16(part + 2, (uint32_t)(p - m - 4));
    sha256_begin(&t->said);
    sha256_add(&t->said, m, (uint32_t)(p - m));
    record(t, R_HANDSHAKE, m, (uint32_t)(p - m), 0);
}

// ---- certificates (X.509) ------------------------------------------------

typedef struct { const uint8_t *p, *end; } Der;

static int take(Der *d, int tag, Der *in) { // the next thing, if it is of this kind
    if (d->end - d->p < 2 || d->p[0] != tag) return 0;
    uint32_t n = d->p[1];
    const uint8_t *p = d->p + 2;
    if (n > 127) {
        int k = (int)(n & 127);
        if (k < 1 || k > 3 || d->end - p < k) return 0;
        for (n = 0; k; k--) n = n << 8 | *p++;
    }
    if (n > (uint32_t)(d->end - p)) return 0;
    *in = (Der){p, p + n};
    d->p = p + n;
    return 1;
}

static int is(const Der *d, const char *bytes, uint32_t n) { return (uint32_t)(d->end - d->p) == n && equal(d->p, bytes, n); }

static uint32_t when(Der *d) { // seconds since 1970; 0 if unreadable
    Der t;
    int year = 0, two = 1;
    if (!take(d, 0x17, &t)) {
        if (!take(d, 0x18, &t)) return 0;
        two = 0;
    }
    const uint8_t *p = t.p;
    if (t.end - p != (two ? 13 : 15)) return 0;
    for (const uint8_t *q = p; q < t.end - 1; q++) if (*q < '0' || *q > '9') return 0;
    #define TWO(i) ((p[i] - '0') * 10 + p[(i) + 1] - '0')
    if (two) year = TWO(0) + (TWO(0) < 50 ? 2000 : 1900);
    else year = TWO(0) * 100 + TWO(2), p += 2;
    int month = TWO(2), day = TWO(4);
    if (year > 2100) return 0xffffffff;
    if (year < 1970 || month < 1 || month > 12) return 0;
    year -= month < 3;
    int era = year / 400, yoe = year - era * 400, doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    uint32_t days = (uint32_t)(era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468);
    return days * 86400 + (uint32_t)(TWO(6) * 3600 + TWO(8) * 60 + TWO(10));
}

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int name_fits(const Der *d, const char *name) { // "*." stands for exactly one part
    const uint8_t *p = d->p;
    if (d->end - p > 2 && p[0] == '*' && p[1] == '.') {
        while (*name && *name != '.') name++;
        p++;
        for (const uint8_t *q = p + 1;; q++) { // and never for a whole top level
            if (q == d->end) return 0;
            if (*q == '.') break;
        }
    }
    while (p < d->end && *name && lower(*p) == lower(*name)) p++, name++;
    return p == d->end && !*name;
}

static int read_key(Der *algorithm, const Der *bits, const uint8_t **key) { // its size, 0 if it is of a kind we do not know
    Der oid, curve, d = {bits->p + 1, bits->end}, seq, n;
    if (bits->end - bits->p < 2 || *bits->p || !take(algorithm, 6, &oid)) return 0;
    if (is(&oid, "\x2a\x86\x48\x86\xf7\x0d\x01\x01\x01", 9)) {
        if (!take(&d, 0x30, &seq) || !take(&seq, 2, &n) || !take(&seq, 2, &d) || !is(&d, "\1\0\1", 3)) return 0;
        while (n.p < n.end && !*n.p) n.p++;
        *key = n.p;
        long size = (long)(n.end - n.p);
        return size == 256 || size == 384 || size == 512 ? (int)size : 0;
    }
    if (!is(&oid, "\x2a\x86\x48\xce\x3d\x02\x01", 7) || !take(algorithm, 6, &curve)) return 0;
    int size = is(&curve, "\x2a\x86\x48\xce\x3d\x03\x01\x07", 8) ? 32 : is(&curve, "\x2b\x81\x04\x00\x22", 5) ? 48 : 0;
    *key = d.p + 1;
    return size && d.end - d.p == 1 + 2 * size && *d.p == 4 ? size : 0;
}

static uint32_t key_bytes(int size) { return (uint32_t)(size > 48 ? size : 2 * size); }

static int read_signature(Der d, int size, uint8_t *r, uint8_t *s) { // two numbers, to a fixed size
    Der seq, v;
    if (!take(&d, 0x30, &seq) || d.p != d.end) return 0;
    for (int i = 0; i < 2; i++) {
        if (!take(&seq, 2, &v)) return 0;
        while (v.p < v.end && !*v.p) v.p++;
        if (v.end - v.p > size) return 0;
        uint8_t *to = i ? s : r;
        memset(to, 0, (uint32_t)size);
        memcpy(to + size - (v.end - v.p), v.p, (uint32_t)(v.end - v.p));
    }
    return seq.p == seq.end;
}

static const char *read_cert(Cert *c, const uint8_t *p, uint32_t n, const char *name, uint32_t now) {
    static const char odd[] = "its certificate is unreadable";
    Der d = {p, p + n}, cert, all, v, key, bits, list, sig;
    memset(c, 0, sizeof *c);
    c->path = -1;
    if (!take(&d, 0x30, &cert)) return odd;
    c->signed_part = cert.p;
    if (!take(&cert, 0x30, &all)) return odd;
    c->signed_n = (uint32_t)(cert.p - c->signed_part);
    if (!take(&cert, 0x30, &v) || !take(&v, 6, &key) || !take(&cert, 3, &sig)) return odd;
    c->hash = is(&key, "\x2a\x86\x48\xce\x3d\x04\x03\x02", 8) ? 32 : is(&key, "\x2a\x86\x48\xce\x3d\x04\x03\x03", 8) ? 48 : 0; // 0: not one we can check
    if (key.end - key.p == 9 && equal(key.p, "\x2a\x86\x48\x86\xf7\x0d\x01\x01", 8) && key.p[8] >= 11 && key.p[8] <= 13) c->rsa = 1, c->hash = 32 + 16 * (key.p[8] - 11);
    if (sig.end - sig.p < 2 || *sig.p) return odd;
    c->sig = sig.p + 1, c->sig_n = (int)(sig.end - sig.p - 1);
    if (!take(&all, 0xa0, &v) || !take(&all, 2, &v) || !take(&all, 0x30, &v)) return odd;
    c->issuer = all.p;
    if (!take(&all, 0x30, &v)) return odd;
    c->issuer_n = (uint32_t)(all.p - c->issuer);
    if (!take(&all, 0x30, &v)) return odd;
    uint32_t from = when(&v), to = when(&v);
    if (!from || !to) return odd;
    if (now < from || now > to) return "its certificate has expired, or our clock is wrong";
    c->subject = all.p;
    if (!take(&all, 0x30, &v)) return odd;
    c->subject_n = (uint32_t)(all.p - c->subject);
    if (!take(&all, 0x30, &key) || !take(&key, 0x30, &v) || !take(&key, 3, &bits)) return odd;
    c->size = read_key(&v, &bits, &c->key);
    take(&all, 0x81, &v), take(&all, 0x82, &v);
    if (!take(&all, 0xa3, &v) || !take(&v, 0x30, &list)) return odd;
    while (list.p < list.end) {
        Der one, oid, flag, in, x;
        int critical = 0;
        if (!take(&list, 0x30, &one) || !take(&one, 6, &oid)) return odd;
        if (take(&one, 1, &flag)) critical = flag.p < flag.end && *flag.p;
        if (!take(&one, 4, &in)) return odd;
        if (is(&oid, "\x55\x1d\x13", 3)) { // may it vouch for others, and how many steps down?
            if (!take(&in, 0x30, &x)) return odd;
            if (take(&x, 1, &flag)) c->is_ca = flag.p < flag.end && *flag.p;
            if (take(&x, 2, &flag)) c->path = flag.end - flag.p == 1 && *flag.p < 100 ? *flag.p : 0;
        } else if (is(&oid, "\x55\x1d\x11", 3)) { // the names it is for
            if (!take(&in, 0x30, &x)) return odd;
            while (x.p < x.end) {
                if (take(&x, 0x82, &v)) c->for_us |= name_fits(&v, name);
                else if (!take(&x, *x.p, &v)) return odd;
            }
        } else if (critical && !is(&oid, "\x55\x1d\x0f", 3) && !is(&oid, "\x55\x1d\x25", 3)) return "its certificate has rules we do not know";
    }
    return 0;
}

static int vouched(const Cert *c, int size, const uint8_t *key) {
    uint8_t h[64], r[48], s[48];
    Der d = {c->sig, c->sig + c->sig_n};
    if (!c->hash || !size || c->rsa != (size > 48)) return 0;
    if (c->hash == 32) sha256(c->signed_part, c->signed_n, h);
    else if (c->hash == 48) sha384(c->signed_part, c->signed_n, h);
    else sha512(c->signed_part, c->signed_n, h);
    if (c->rsa) return signed_rsa(size, key, h, c->hash, 0, c->sig, c->sig_n);
    if (!read_signature(d, size, r, s)) return 0;
    return signed_by(size, key, h, c->hash, r, s);
}

static void on_certificates(Tls *t, const uint8_t *p, uint32_t n) {
    uint32_t now = plat_utc();
    if (!now) return bad(t, "we do not know the time yet");
    if (n < 4 || p[0] || get24(p + 1) != n - 4) return bad(t, "its certificate is unreadable");
    const uint8_t *end = p + n;
    for (p += 4, t->certs = 0; p < end && t->certs < CHAIN;) {
        if (end - p < 3 || get24(p) + 5 > (uint32_t)(end - p)) return bad(t, "its certificate is unreadable");
        uint32_t len = get24(p);
        const char *why = read_cert(&t->cert[t->certs], p + 3, len, t->name, now);
        if (why && !t->certs) return bad(t, why);
        if (why) break; // one further up that we may not need
        t->certs++;
        p += 3 + len;
        if (get16(p) + 2 > (uint32_t)(end - p)) return bad(t, "its certificate is unreadable");
        p += 2 + get16(p);
    }
    if (!t->certs) return bad(t, "it has no certificate");
    if (!t->cert[0].for_us) return bad(t, "its certificate is for another name");
    if (!t->cert[0].size) return bad(t, "its certificate is of a kind we do not know");
    t->leaf_size = t->cert[0].size;
    memcpy(t->leaf, t->cert[0].key, key_bytes(t->leaf_size));
    t->checking = 1;
}

static void check_one(Tls *t) { // follows who vouches for whom, one a time, up to an authority we know
    const Cert *c = &t->cert[t->checking - 1], *up = c + 1;
    for (const uint8_t *r = roots; r[0] | r[1];) {
        uint32_t name_n = r[0] | (uint32_t)r[1] << 8;
        int size = r[2] | r[3] << 8;
        const uint8_t *name = r + 4, *key = name + name_n;
        r = key + key_bytes(size);
        if (c->issuer_n != name_n || !equal(c->issuer, name, name_n) || !vouched(c, size, key)) continue;
        t->checking = 0;
        return;
    }
    if (t->checking == t->certs) return bad(t, "nobody we trust vouches for it");
    if (!up->is_ca || (up->path >= 0 && up->path < t->checking - 1) || c->issuer_n != up->subject_n || !equal(c->issuer, up->subject, c->issuer_n) ||
        !vouched(c, up->size, up->key)) return bad(t, "its certificate is not genuine");
    t->checking++;
}

// ---- the conversation ----------------------------------------------------

static void on_server_hello(Tls *t, const uint8_t *m, uint32_t n) {
    static const uint8_t none[32];
    uint8_t shared[32], h[32], s[32];
    const uint8_t *p = m + 38, *end = m + n, *share = 0;
    int version = 0;
    if (n < 40 || p[0] > 32 || p + 1 + p[0] + 5 > end) return bad(t, "its hello is unreadable");
    p += 1 + p[0];
    if (get16(p) != 0x1303 || p[2]) return bad(t, "it wants another cipher");
    p += 3;
    if (get16(p) != (uint32_t)(end - p - 2)) return bad(t, "its hello is unreadable");
    for (p += 2; end - p >= 4 && get16(p + 2) + 4 <= (uint32_t)(end - p); p += 4 + get16(p + 2)) {
        if (get16(p) == 43 && get16(p + 2) == 2) version = (int)get16(p + 4);
        if (get16(p) == 51 && get16(p + 2) == 36 && get16(p + 4) == 29 && get16(p + 6) == 32) share = p + 8;
    }
    if (version != 0x0304 || !share) return bad(t, "it does not speak TLS 1.3 our way");
    x25519(shared, t->mine, share);
    memset(t->mine, 0, 32);
    if (equal(shared, none, 32)) return bad(t, "its key is not a real one");
    hmac_sha256(none, 32, none, 32, t->master);
    step_secret(t->master, shared);
    so_far(t, h);
    derive(t->master, "s hs traffic", h, 32, s, 32), set_way(&t->in, s);
    derive(t->master, "c hs traffic", h, 32, s, 32), set_way(&t->out, s);
    t->locked = 1, t->state = REST, t->expect = EXTENSIONS;
}

static void on_verify(Tls *t, const uint8_t *p, uint32_t n) { // it proves that it has the key its certificate names
    uint8_t b[64 + 34 + 32], h[48], r[48], s[48];
    memset(b, 32, 64);
    memcpy(b + 64, "TLS 1.3, server CertificateVerify", 34);
    so_far(t, b + 98);
    if (n < 4 || get16(p + 2) != n - 4) return bad(t, "its proof is unreadable");
    uint32_t kind = get16(p);
    Der d = {p + 4, p + n};
    if (t->leaf_size > 48) {
        int size = kind == 0x0804 ? 32 : kind == 0x0805 ? 48 : 0;
        if (size == 32) sha256(b, sizeof b, h);
        else sha384(b, sizeof b, h);
        if (!size || !signed_rsa(t->leaf_size, t->leaf, h, size, 1, p + 4, (int)n - 4)) return bad(t, "it does not have the key of its certificate");
        t->expect = FINISHED;
        return;
    }
    if (kind != (t->leaf_size == 32 ? 0x0403 : 0x0503) || !read_signature(d, t->leaf_size, r, s)) return bad(t, "its proof is unreadable");
    if (t->leaf_size == 32) sha256(b, sizeof b, h);
    else sha384(b, sizeof b, h);
    if (!signed_by(t->leaf_size, t->leaf, h, t->leaf_size, r, s)) return bad(t, "it does not have the key of its certificate");
    t->expect = FINISHED;
}

static void finished(const Way *w, const uint8_t *h, uint8_t out[32]) {
    uint8_t k[32];
    derive(w->secret, "finished", 0, 0, k, 32);
    hmac_sha256(k, 32, h, 32, out);
}

static void on_finished(Tls *t, const uint8_t *m, uint32_t n) {
    static const uint8_t none[32], one[1] = {1};
    uint8_t h[32], mine[36] = {FINISHED, 0, 0, 32}, in[32], out[32];
    so_far(t, h);
    finished(&t->in, h, out);
    if (n != 36 || !equal(out, m + 4, 32)) return bad(t, "someone changed the conversation");
    sha256_add(&t->said, m, n);
    so_far(t, h);
    finished(&t->out, h, mine + 4);
    record(t, R_CIPHER, one, 1, 0); // means nothing, but some boxes on the way expect it
    record(t, R_HANDSHAKE, mine, 36, 1);
    step_secret(t->master, none);
    derive(t->master, "s ap traffic", h, 32, in, 32), set_way(&t->in, in);
    derive(t->master, "c ap traffic", h, 32, out, 32), set_way(&t->out, out);
    memset(t->master, 0, 32);
    t->state = READY;
}

static void messages(Tls *t) {
    while (t->state != BAD) {
        if (t->checking) {
            check_one(t);
            if (t->checking || t->state == BAD) return; // more next time: a signature takes a while
            t->expect = VERIFY;
        } else {
            if (t->msg_n < 4) return;
            uint32_t n = 4 + get24(t->msg + 1);
            if (n > MESSAGE) return bad(t, "it says too much at once");
            if (t->msg_n < n) return;
            const uint8_t *m = t->msg;
            int kind = m[0];
            if (t->state == READY) {
                if (kind == KEY_UPDATE && n == 5) {
                    uint8_t s[32], again[5] = {KEY_UPDATE, 0, 0, 1, 0};
                    if (t->msg_n != n) return bad(t, "it changed keys halfway");
                    derive(t->in.secret, "traffic upd", 0, 0, s, 32), set_way(&t->in, s);
                    if (m[4] == 1) {
                        if (!flush(t)) return bad(t, "it changed keys too often");
                        record(t, R_HANDSHAKE, again, 5, 1);
                        derive(t->out.secret, "traffic upd", 0, 0, s, 32), set_way(&t->out, s);
                    }
                } else if (kind != TICKET) return bad(t, "it said something unexpected");
            } else if (t->state == HELLO) {
                if (kind != SERVER_HELLO || t->msg_n != n) return bad(t, "it said something unexpected");
                sha256_add(&t->said, m, n);
                on_server_hello(t, m, n);
            } else {
                if (kind != t->expect) return bad(t, kind == 13 ? "it wants to know who we are" : "it said something unexpected");
                if (kind == FINISHED && t->msg_n != n) return bad(t, "it said something unexpected");
                if (kind == VERIFY) on_verify(t, m + 4, n - 4);
                if (kind == FINISHED) on_finished(t, m, n);
                else sha256_add(&t->said, m, n);
                if (kind == EXTENSIONS) t->expect = CERTIFICATE;
                if (kind == CERTIFICATE) {
                    on_certificates(t, m + 4, n - 4);
                    continue; // still needed until they are checked
                }
            }
        }
        if (t->state == BAD) return;
        uint32_t n = 4 + get24(t->msg + 1);
        t->msg_n -= n;
        for (uint32_t i = 0; i < t->msg_n; i++) t->msg[i] = t->msg[n + i];
    }
}

static int one_record(Tls *t) { // 1 if there was one
    uint32_t want = 5;
    for (int i = 0; i < 2; i++) {
        while (t->have < want) {
            int n = plat_read(t->call, t->rec + t->have, (int)(want - t->have));
            if (!n) return 0;
            t->have += (uint32_t)n;
        }
        want = 5 + get16(t->rec + 3);
        if (want > RECORD || want == 5) return bad(t, "it does not speak TLS"), 0;
    }
    uint8_t *p = t->rec + 5, iv[12];
    uint32_t n = t->have - 5;
    int kind = t->rec[0];
    t->have = 0;
    if (kind == R_CIPHER && t->state != READY) return 1;
    if (t->locked) {
        if (kind != R_DATA || n < 17) return bad(t, "it stopped using our keys"), 0;
        nonce(&t->in, iv);
        n -= 16;
        if (!unseal(t->in.key, iv, t->rec, 5, p, n, p + n)) return bad(t, "someone changed the conversation"), 0;
        while (n && !p[n - 1]) n--; // filling
        if (!n) return bad(t, "it said something unexpected"), 0;
        kind = p[--n];
    }
    if (kind == R_ALERT) {
        if (n == 2 && !p[1] && t->state == READY) t->state = OVER;
        else bad(t, n == 2 && p[1] == 40 ? "we have no cipher in common" : "it ended the conversation");
        return 0;
    }
    if (kind == R_HANDSHAKE) {
        if (n > MESSAGE - t->msg_n) return bad(t, "it says too much at once"), 0;
        memcpy(t->msg + t->msg_n, p, n);
        t->msg_n += n;
    } else if (kind == R_DATA && t->state == READY && !t->msg_n) t->data_at = 5, t->data_n = n;
    else return bad(t, "it said something unexpected"), 0;
    return 1;
}

static void work(Tls *t) {
    if (t->state == CLOSED || t->state == OVER || t->state == BAD) return;
    int s = plat_state(t->call);
    if (s == CALL_WAIT) return;
    if (t->state == CALLING) {
        if (s == CALL_FAILED) return bad(t, "no connection");
        say_hello(t);
        t->state = HELLO;
        flush(t);
        return; // that took a while
    }
    flush(t);
    if (t->checking) return messages(t);
    while (!t->data_n && !t->checking && t->state != BAD && t->state != OVER && one_record(t)) {
        int before = t->state;
        messages(t);
        if (t->state != before) break;
    }
    flush(t);
    if ((s == CALL_FAILED || (s == CALL_ENDED && !plat_read(t->call, t->rec, 0) && !t->have)) && !t->data_n && !t->checking && t->state != OVER && !one_record(t)) bad(t, "the connection was cut");
}

// ---- for the others ------------------------------------------------------

int tls_open(const char *name, int port) {
    Tls *t = lines;
    uint32_t n = 0;
    while (t < lines + LINES && t->state != CLOSED) t++;
    while (name[n]) n++;
    if (t == lines + LINES || n >= sizeof t->name) return -1;
    memset(t, 0, __builtin_offsetof(Tls, rec));
    memcpy(t->name, name, n + 1);
    if ((t->call = plat_open(name, port)) < 0) return -1;
    t->state = CALLING, t->why = "";
    return (int)(t - lines);
}

int tls_state(int i) {
    Tls *t = &lines[i];
    work(t);
    return t->state == BAD || t->state == CLOSED ? CALL_FAILED : t->state == READY ? CALL_OPEN : t->state == OVER ? CALL_ENDED : CALL_WAIT;
}

int tls_write(int i, const void *p, int n) {
    Tls *t = &lines[i];
    if (t->state != READY || !flush(t)) return 0;
    if (n > PIECE) n = PIECE;
    if (n > 0) record(t, R_DATA, p, (uint32_t)n, 1), flush(t);
    return n;
}

int tls_read(int i, void *p, int n) {
    Tls *t = &lines[i];
    if (!t->data_n) work(t);
    if ((uint32_t)n > t->data_n) n = (int)t->data_n;
    memcpy(p, t->rec + t->data_at, (uint32_t)n);
    t->data_at += (uint32_t)n, t->data_n -= (uint32_t)n;
    return n;
}

void tls_close(int i) {
    static const uint8_t bye[2] = {1, 0};
    Tls *t = &lines[i];
    if (t->state == READY && flush(t)) record(t, R_ALERT, bye, 2, 1), flush(t);
    if (t->state != CLOSED) plat_close(t->call);
    memset(t, 0, sizeof *t);
}

const char *tls_why(int i) { return lines[i].why ? lines[i].why : ""; }
