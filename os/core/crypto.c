#include "crypto.h"

int equal(const void *a, const void *b, uint32_t n) { // takes as long whatever differs
    const uint8_t *p = a, *q = b;
    uint8_t d = 0;
    while (n--) d |= *p++ ^ *q++;
    return !d;
}

static uint32_t get(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }
static uint32_t rol(uint32_t x, int n) { return x << n | x >> (32 - n); }

static void block(uint32_t h[5], const uint32_t m[16]) {
    uint32_t w[80], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        w[i] = i < 16 ? m[i] : rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t f = i < 20 ? (d ^ (b & (c ^ d))) + 0x5a827999 : i < 40 ? (b ^ c ^ d) + 0x6ed9eba1 :
                     i < 60 ? ((b & c) | (d & (b | c))) + 0x8f1bbcdc : (b ^ c ^ d) + 0xca62c1d6;
        uint32_t t = rol(a, 5) + f + e + w[i];
        e = d, d = c, c = rol(b, 30), b = a, a = t;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
}

static const uint32_t start[5] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};

// The rest of a hash; before: bytes already in it, a multiple of 64.
static void finish(uint32_t h[5], const uint8_t *p, uint32_t len, uint32_t before) {
    uint32_t m[16], total = before + len;
    for (; len >= 64; len -= 64, p += 64) {
        for (int i = 0; i < 16; i++) m[i] = get(p + i * 4);
        block(h, m);
    }
    uint8_t last[128] = {0};
    __builtin_memcpy(last, p, len);
    last[len] = 0x80;
    uint32_t n = len < 56 ? 64 : 128;
    put(last + n - 8, total >> 29), put(last + n - 4, total << 3);
    for (uint32_t k = 0; k < n; k += 64) {
        for (int i = 0; i < 16; i++) m[i] = get(last + k + i * 4);
        block(h, m);
    }
}

static void out20(const uint32_t h[5], uint8_t *out) { for (int i = 0; i < 5; i++) put(out + i * 4, h[i]); }

void sha1(const void *data, uint32_t len, uint8_t out[20]) {
    uint32_t h[5];
    __builtin_memcpy(h, start, 20);
    finish(h, data, len, 0);
    out20(h, out);
}

void hmac_key(Hmac *h, const void *key, uint32_t len) {
    uint8_t k[64] = {0};
    if (len > 64) sha1(key, len, k);
    else __builtin_memcpy(k, key, len);
    uint32_t a[16], b[16];
    for (int i = 0; i < 16; i++) a[i] = get(k + i * 4) ^ 0x36363636, b[i] = get(k + i * 4) ^ 0x5c5c5c5c;
    __builtin_memcpy(h->in, start, 20), __builtin_memcpy(h->out, start, 20);
    block(h->in, a), block(h->out, b);
}

static void outer(const Hmac *h, const uint32_t inner[5], uint32_t out[5]) {
    uint32_t m[16] = {inner[0], inner[1], inner[2], inner[3], inner[4], 0x80000000, [15] = (64 + 20) * 8};
    __builtin_memcpy(out, h->out, 20);
    block(out, m);
}

void hmac_sha1(const Hmac *h, const void *data, uint32_t len, uint8_t out[20]) {
    uint32_t a[5], b[5];
    __builtin_memcpy(a, h->in, 20);
    finish(a, data, len, 64);
    outer(h, a, b);
    out20(b, out);
}

void prf(const uint8_t *key, uint32_t key_len, const char *label, const uint8_t *data, uint32_t len, uint8_t *out, uint32_t out_len) {
    uint8_t m[160], d[20];
    uint32_t n = 0;
    Hmac h;
    hmac_key(&h, key, key_len);
    while (label[n]) m[n] = (uint8_t)label[n], n++;
    m[n++] = 0;
    __builtin_memcpy(m + n, data, len);
    n += len;
    for (uint8_t i = 0; out_len; i++) {
        m[n] = i;
        hmac_sha1(&h, m, n + 1, d);
        uint32_t k = out_len < 20 ? out_len : 20;
        __builtin_memcpy(out, d, k);
        out += k, out_len -= k;
    }
}

void pass_begin(Pass *p, const char *password, const char *name) {
    uint32_t n = 0;
    __builtin_memset(p, 0, sizeof *p);
    while (password[n]) n++;
    hmac_key(&p->key, password, n);
    while (p->name_len < 32 && name[p->name_len]) p->name[p->name_len] = (uint8_t)name[p->name_len], p->name_len++;
}

int pass_step(Pass *p, int rounds) {
    while (rounds-- && p->block < 2) {
        if (!p->round) {
            uint8_t m[36], d[20];
            __builtin_memcpy(m, p->name, p->name_len);
            put(m + p->name_len, (uint32_t)p->block + 1);
            hmac_sha1(&p->key, m, (uint32_t)p->name_len + 4, d);
            for (int i = 0; i < 5; i++) p->t[i] = p->u[i] = get(d + i * 4);
        } else {
            uint32_t m[16] = {p->u[0], p->u[1], p->u[2], p->u[3], p->u[4], 0x80000000, [15] = (64 + 20) * 8}, a[5];
            __builtin_memcpy(a, p->key.in, 20);
            block(a, m);
            outer(&p->key, a, p->u);
            for (int i = 0; i < 5; i++) p->t[i] ^= p->u[i];
        }
        if (++p->round < 4096) continue;
        uint8_t d[20];
        out20(p->t, d);
        __builtin_memcpy(p->out + p->block * 20, d, p->block ? 12 : 20);
        p->round = 0, p->block++;
    }
    return p->block == 2;
}

// ---- AES-128 -------------------------------------------------------------

static uint8_t box[256], unbox[256];
static uint8_t twice(uint8_t x) { return (uint8_t)(x << 1 ^ (x >> 7) * 0x1b); }

static uint8_t times(uint8_t a, uint8_t b) {
    uint8_t r = 0;
    for (; b; b >>= 1, a = twice(a)) if (b & 1) r ^= a;
    return r;
}

static void expand(const uint8_t key[16], uint8_t k[176]) {
    if (!box[0]) { // the substitution table, from its definition
        uint8_t p = 1, q = 1;
        do {
            p = (uint8_t)(p ^ twice(p));                                   // times 3
            q ^= q << 1, q ^= q << 2, q ^= q << 4, q ^= (q >> 7) * 0x09;    // divided by 3
            uint8_t v = (uint8_t)(q ^ (q << 1 | q >> 7) ^ (q << 2 | q >> 6) ^ (q << 3 | q >> 5) ^ (q << 4 | q >> 4) ^ 0x63);
            box[p] = v, unbox[v] = p;
        } while (p != 1);
        box[0] = 0x63, unbox[0x63] = 0;
    }
    __builtin_memcpy(k, key, 16);
    uint8_t c = 1;
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4] = {k[i - 4], k[i - 3], k[i - 2], k[i - 1]};
        if (i % 16 == 0) {
            uint8_t f = t[0];
            t[0] = box[t[1]] ^ c, t[1] = box[t[2]], t[2] = box[t[3]], t[3] = box[f];
            c = twice(c);
        }
        for (int j = 0; j < 4; j++) k[i + j] = k[i - 16 + j] ^ t[j];
    }
}

static void encrypt(const uint8_t k[176], uint8_t s[16]) {
    for (int i = 0; i < 16; i++) s[i] ^= k[i];
    for (int r = 1; r <= 10; r++) {
        uint8_t t[16];
        for (int i = 0; i < 16; i++) t[i] = box[s[(i + (i & 3) * 4) & 15]];
        for (int c = 0; c < 16; c += 4) {
            uint8_t *a = t + c, all = a[0] ^ a[1] ^ a[2] ^ a[3], f = a[0];
            if (r < 10) for (int j = 0; j < 4; j++) a[j] ^= all ^ twice(a[j] ^ (j == 3 ? f : a[j + 1]));
        }
        for (int i = 0; i < 16; i++) s[i] = t[i] ^ k[r * 16 + i];
    }
}

static void decrypt(const uint8_t k[176], uint8_t s[16]) {
    for (int r = 10; r; r--) {
        uint8_t t[16];
        for (int i = 0; i < 16; i++) t[i] = s[i] ^ k[r * 16 + i];
        for (int c = 0; c < 16 && r < 10; c += 4) {
            uint8_t a[4];
            __builtin_memcpy(a, t + c, 4);
            for (int j = 0; j < 4; j++) t[c + j] = times(a[j], 14) ^ times(a[(j + 1) & 3], 11) ^ times(a[(j + 2) & 3], 13) ^ times(a[(j + 3) & 3], 9);
        }
        for (int i = 0; i < 16; i++) s[(i + (i & 3) * 4) & 15] = unbox[t[i]];
    }
    for (int i = 0; i < 16; i++) s[i] ^= k[i];
}

void aes_wrap(const uint8_t key[16], const uint8_t *in, uint32_t len, uint8_t *out) {
    uint8_t k[176], b[16];
    expand(key, k);
    __builtin_memset(b, 0xa6, 8);
    __builtin_memcpy(out + 8, in, len);
    uint32_t n = len / 8;
    for (uint32_t t = 1, j = 0; j < 6; j++)
        for (uint32_t i = 1; i <= n; i++, t++) {
            __builtin_memcpy(b + 8, out + i * 8, 8);
            encrypt(k, b);
            put(b + 4, get(b + 4) ^ t);
            __builtin_memcpy(out + i * 8, b + 8, 8);
        }
    __builtin_memcpy(out, b, 8);
}

int aes_unwrap(const uint8_t key[16], const uint8_t *in, uint32_t len, uint8_t *out) {
    static const uint8_t want[8] = {0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6, 0xa6};
    if (len < 24 || len & 7) return 0;
    uint8_t k[176], b[16];
    expand(key, k);
    uint32_t n = len / 8 - 1;
    __builtin_memcpy(b, in, 8);
    __builtin_memmove(out, in + 8, len - 8);
    for (uint32_t t = 6 * n; t; t--) {
        uint8_t *r = out + ((t - 1) % n) * 8;
        put(b + 4, get(b + 4) ^ t);
        __builtin_memcpy(b + 8, r, 8);
        decrypt(k, b);
        __builtin_memcpy(r, b + 8, 8);
    }
    return equal(b, want, 8);
}
