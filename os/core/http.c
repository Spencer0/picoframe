// HTTP 1.1, plain or over TLS. Keeps the connection to the last server open: the next page is then much faster.
#include "http.h"
#include "plat.h"
#include "tls.h"

enum { BODY = 6 << 20, HEADS = 16384 };
_Alignas(8) char http_body[BODY + 1];
char http_url[512], http_type[64];
int http_size, http_status;
const char *http_why = "";

static int id, busy, line = -1, secure, reused, hops, sent, head_n, in_body, chunked, chunk_left, keep, skipping, got_any;
static long long left; // of the body, -1 until the connection ends
static char host[128], request[2048], heads[HEADS];
static int port, request_n, body_len;
static const char *method, *body_at;
static Head extra[6];
static int extra_n;

static int length(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}
static int starts(const char *s, const char *with) {
    for (; *with; s++, with++) if ((*s >= 'A' && *s <= 'Z' ? *s + 32 : *s) != *with) return 0;
    return 1;
}
static int put(char *to, int at, int size, const char *s) {
    while (*s && at < size - 1) to[at++] = *s++;
    return to[at] = 0, at;
}

int url_join(const char *base, const char *to, char *out, int size) {
    int n = 0, slash = 0;
    while (*to == ' ') to++;
    if (starts(to, "http://") || starts(to, "https://")) n = put(out, 0, size, to);
    else {
        for (const char *s = to; *s && *s != '/' && *s != '?' && *s != '#'; s++) if (*s == ':') return 0; // mailto: and such
        int root = 0, path;
        while (base[root] && base[root] != ':') root++;
        if (to[0] == '/' && to[1] == '/') {
            for (; n <= root && n < size - 1; n++) out[n] = base[n];
        } else {
            root += 3;
            while (base[root] && base[root] != '/' && base[root] != '?') root++;
            path = root;
            for (int i = root; base[i] && base[i] != '?' && base[i] != '#'; i++) if (base[i] == '/') path = i + 1;
            int keep_n = *to == '/' ? root : path;
            if (*to == '?' || *to == '#' || !*to) for (keep_n = root; base[keep_n] && base[keep_n] != '?' && base[keep_n] != '#';) keep_n++;
            for (; n < keep_n && n < size - 1; n++) out[n] = base[n];
            if (*to != '/' && n == root) slash = 1;
        }
        out[n] = 0;
        if (slash) n = put(out, n, size, "/");
        n = put(out, n, size, to);
    }
    for (int i = 0; i < n; i++) {
        if (out[i] == '#') out[i] = 0, n = i;
        else if ((unsigned char)out[i] <= ' ' || out[i] == '"') return 0;
    }
    return n < size - 1;
}

static void hang_up(void) {
    if (line >= 0) {
        if (secure) tls_close(line);
        else plat_close(line);
    }
    line = -1;
}

static int fail(const char *why) {
    hang_up();
    http_why = why, busy = 0;
    return HTTP_FAILED;
}

static void again(void) { // the same request from its start, on a new or the open connection
    sent = head_n = in_body = chunked = chunk_left = skipping = got_any = 0;
    http_size = http_status = 0, http_body[0] = 0;
    left = -1;
}

static int go(void) { // to http_url
    char name[128];
    const char *s = http_url;
    int tls = starts(s, "https://"), n = 0, p = tls ? 443 : 80;
    if (!tls && !starts(s, "http://")) return 0;
    for (s += tls ? 8 : 7; *s && *s != '/' && *s != '?' && *s != ':' && n < 127; s++) name[n++] = *s;
    name[n] = 0;
    if (*s == ':') for (p = 0, s++; *s >= '0' && *s <= '9'; s++) p = p * 10 + *s - '0';
    if (!n || (*s && *s != '/' && *s != '?')) return 0;
    int same = line >= 0 && keep && tls == secure && p == port && !*(length(name) == length(host) && starts(host, name) ? "" : "x");
    if (same) same = (secure ? tls_state(line) : plat_state(line)) == CALL_OPEN;
    if (!same) hang_up();
    secure = tls, port = p, reused = same;
    put(host, 0, sizeof host, name);
    int r = put(request, 0, sizeof request, method);
    r = put(request, r, sizeof request, *s == '/' ? " " : " /");
    r = put(request, r, sizeof request, s);
    r = put(request, r, sizeof request, " HTTP/1.1\r\nHost: ");
    r = put(request, r, sizeof request, host);
    r = put(request, r, sizeof request, "\r\nUser-Agent: picoframe/1.0\r\nAccept: */*\r\n");
    for (int i = 0; i < extra_n; i++) {
        r = put(request, r, sizeof request, extra[i].name);
        r = put(request, r, sizeof request, ": ");
        r = put(request, r, sizeof request, extra[i].value);
        r = put(request, r, sizeof request, "\r\n");
    }
    if (body_len) {
        char d[12];
        int k = 12, v = body_len;
        d[--k] = 0;
        do d[--k] = (char)('0' + v % 10); while (v /= 10);
        r = put(request, r, sizeof request, "Content-Length: ");
        r = put(request, r, sizeof request, d + k);
        r = put(request, r, sizeof request, "\r\n");
    }
    request_n = put(request, r, sizeof request, "\r\n");
    again();
    if (request_n >= (int)sizeof request - 1) return 0;
    if (line < 0) line = tls ? tls_open(host, port) : plat_open(host, port);
    return line >= 0;
}

int http_ask(const char *m, const char *url, const Head *more, int count, const char *body, int len) {
    if (busy) hang_up();
    method = m, body_at = body, body_len = len, hops = 0;
    for (extra_n = 0; extra_n < count && extra_n < 6; extra_n++) extra[extra_n] = more[extra_n];
    put(http_url, 0, sizeof http_url, url);
    http_why = "", busy = 1;
    id++;
    if (!go()) fail("that is not an address we can go to");
    return id;
}

int http_idle(void) { return !busy; }
int http_get(const char *url) { return http_ask("GET", url, 0, 0, 0, 0); }

static const char *header(const char *name) { // its value, up to the end of the line
    for (const char *s = heads; *s; s++) if (s[0] == '\n' && starts(s + 1, name)) {
        for (s += 1 + length(name); *s == ' ' || *s == '\t'; s++) {}
        return s;
    }
    return 0;
}

static int done(void) {
    if (!keep) hang_up();
    busy = 0;
    http_body[http_size] = 0;
    return HTTP_DONE;
}

static int on_heads(void) { // 1 if the body follows, 0 to go on elsewhere
    const char *v;
    if (!starts(heads, "http/1.") || head_n < 12) return fail("that was not a web page"), 0;
    http_status = (heads[9] - '0') * 100 + (heads[10] - '0') * 10 + heads[11] - '0';
    if (http_status / 100 == 1) { // not the real answer yet
        head_n = 0;
        return 1;
    }
    keep = heads[7] == '1' && !((v = header("connection:")) && starts(v, "close"));
    http_type[0] = 0;
    if ((v = header("content-type:"))) for (int i = 0; i < 63 && v[i] > ' ' && v[i] != ';'; i++) http_type[i] = v[i], http_type[i + 1] = 0;
    chunked = (v = header("transfer-encoding:")) && starts(v, "chunked");
    if (!chunked && (v = header("content-length:"))) for (left = 0; *v >= '0' && *v <= '9' && left < 1ll << 40; v++) left = left * 10 + *v - '0';
    if (http_status == 204 || http_status == 304) left = 0, chunked = 0;
    if (left < 0 && !chunked) keep = 0;
    if (http_status >= 301 && http_status <= 308 && http_status != 304 && (v = header("location:"))) {
        static char to[512], from[512];
        int n = 0, was_secure = secure;
        while (v[n] >= ' ' && n < 511) to[n] = v[n], n++;
        to[n] = 0;
        put(from, 0, sizeof from, http_url);
        keep = 0;
        if (++hops > 6) return fail("it keeps sending us elsewhere"), 0;
        if (!url_join(from, to, http_url, sizeof http_url)) return fail("it sends us somewhere we cannot go"), 0;
        if (was_secure && !starts(http_url, "https://")) return fail("it sends us to an unprotected page"), 0;
        if (http_status <= 303 && (http_status == 303 || body_len)) method = "GET", body_len = 0;
        int k = 0;
        while (from[k] && from[k] == http_url[k]) k++;
        int slashes = 0;
        for (int i = 0; i < k; i++) slashes += from[i] == '/';
        if (slashes < 3) extra_n = 0; // another place: what we said about ourselves is not for them
        hang_up();
        if (!go()) fail("it sends us somewhere we cannot go");
        return 0;
    }
    in_body = 1;
    return 1;
}

static void store(char c) { if (http_size < BODY) http_body[http_size++] = c; }

static int on_body(const char *p, int n) { // 1 when it is complete
    if (!chunked) {
        for (int i = 0; i < n && left; i++) store(p[i]), left -= left > 0;
        return !left;
    }
    enum { SIZE, REST_OF_LINE, DATA, AFTER, TRAILER };
    for (int i = 0; i < n; i++) {
        char c = p[i];
        switch (skipping) {
        case SIZE: {
            int v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
            if (v >= 0) chunk_left = chunk_left > 0x3ffffff ? 0x3ffffff : chunk_left * 16 + v;
            else if (c == '\n') skipping = chunk_left ? DATA : TRAILER, left = 0;
            else skipping = REST_OF_LINE;
            break;
        }
        case REST_OF_LINE: if (c == '\n') skipping = chunk_left ? DATA : TRAILER, left = 0; break;
        case DATA:
            store(c);
            if (!--chunk_left) skipping = AFTER;
            break;
        case AFTER: if (c == '\n') skipping = SIZE; break;
        case TRAILER: // lines, up to an empty one
            if (c == '\n' && !left) return 1;
            if (c == '\n') left = 0;
            else if (c != '\r') left = 1;
        }
    }
    return 0;
}

int http_state(int which) {
    static char b[4096];
    if (which != id) return http_why = "something else was fetched", HTTP_FAILED;
    if (!busy) return *http_why ? HTTP_FAILED : HTTP_DONE;
    for (int turns = 0; turns < 16; turns++) {
        int s = secure ? tls_state(line) : plat_state(line);
        if (s == CALL_WAIT) return HTTP_BUSY;
        if (s == CALL_OPEN) while (sent < request_n + body_len) {
            const char *p = sent < request_n ? request + sent : body_at + sent - request_n;
            int n = sent < request_n ? request_n - sent : request_n + body_len - sent, k = secure ? tls_write(line, p, n) : plat_write(line, p, n);
            if (!k) break;
            sent += k;
        }
        int n = secure ? tls_read(line, b, sizeof b) : plat_read(line, b, sizeof b);
        if (!n) {
            if (s == CALL_OPEN) return HTTP_BUSY;
            if (reused && !got_any) { // it hung up while we were reading the last page
                hang_up();
                return go() ? HTTP_BUSY : fail("no connection");
            }
            if (s == CALL_ENDED && in_body && left < 0 && !chunked) return done();
            return fail(s == CALL_FAILED && secure && *tls_why(line) ? tls_why(line) : "the connection was cut");
        }
        got_any = 1;
        int i = 0;
        while (!in_body && i < n) {
            if (head_n == HEADS - 1) return fail("that was not a web page");
            heads[head_n++] = b[i++], heads[head_n] = 0;
            if (head_n > 3 && heads[head_n - 1] == '\n' && (heads[head_n - 2] == '\n' || (heads[head_n - 2] == '\r' && heads[head_n - 3] == '\n'))) {
                if (!on_heads()) return busy ? HTTP_BUSY : HTTP_FAILED;
                if (in_body && !left) return done();
            }
        }
        if (in_body && i < n && on_body(b + i, n - i)) return done();
        if (http_size == BODY) return keep = 0, done();
    }
    return HTTP_BUSY;
}
