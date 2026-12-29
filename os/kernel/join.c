// Joining a Wi-Fi network and staying on it. The chip only handles the radio and the encryption;
// logging in and agreeing on keys (WPA2, IEEE 802.11 chapter 12) is done here.
//
// Tune to the network, say hello (authentication), ask to join (association), then four messages
// in which each side proves it knows the password without saying it, and the network hands over
// the keys. The password itself is not kept, only the key made from it and the network's name.
#include "wifi.h"
#include "../core/crypto.h"

enum { NONE, HASH, FIND, TUNE, LOGIN, ASSOCIATE, KEYS, SETTLE, ON, PAUSE, REFUSED };
static int state, tries, fails, looked;
static uint64_t next_at, limit, joined_at, heard_at, alive_at;
static const char *why = "";

typedef struct { char name[33]; uint8_t key[32], mac[6], open; } Saved;
static Saved us;
static int proven; // it has worked before, so a refusal is not a wrong password
static Pass pass;
static Station at;

static uint8_t anonce[32], snonce[32], keys[48], replay[8]; // keys: 16 to sign, 16 to unwrap, 16 for the traffic
static int m1s, have_keys;
static uint32_t readable, unreadable, silent;

// ---- random numbers ------------------------------------------------------
// Everything heard and when it was heard goes in. Enough for what is sent openly here; a secure
// connection to a website will need more thought.

static uint8_t pool[28];

void stir(const void *p, uint32_t n) {
    uint8_t b[20 + 8 + 64];
    uint64_t t = now_us();
    memcpy(b, pool, 20), memcpy(b + 20, &t, 8);
    if (n > 64) n = 64;
    memcpy(b + 28, p, n);
    sha1(b, 28 + n, pool);
}

static void random(uint8_t *out, uint32_t n) {
    static uint32_t count;
    while (n) {
        uint8_t d[20];
        uint32_t k = n < 20 ? n : 20;
        count++;
        stir(&count, 4);
        memcpy(pool + 20, "out", 4);
        sha1(pool, 24, d);
        memcpy(out, d, k);
        out += k, n -= k;
    }
}

// ---- frames --------------------------------------------------------------

static uint8_t frame[512];

static uint8_t *begin(int kind, const uint8_t *to) {
    memset(frame, 0, sizeof frame);
    frame[0] = (uint8_t)kind, frame[1] = kind == 8 || kind == 0x48;
    frame[2] = 0x3a, frame[3] = 1; // how long the answer keeps the air busy, in microseconds
    memcpy(frame + 4, at.id, 6), memcpy(frame + 10, mac, 6), memcpy(frame + 16, to, 6);
    return frame + 24;
}

static void say_hello(void) {
    uint8_t *p = begin(0xb0, at.id);
    p[2] = 1;
    radio_send(frame, 24 + 6, 0);
}

static const uint8_t ours[] = {48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0};

static uint8_t *put_rsn(uint8_t *p) { // AES and a password; for what goes to everyone, whatever the network uses
    memcpy(p, ours, sizeof ours);
    p[7] = at.rsn[7];
    return p + sizeof ours;
}

static void ask_to_join(void) {
    static const uint8_t rates[] = {1, 8, 0x82, 0x84, 0x8b, 0x96, 12, 18, 24, 36, 50, 4, 48, 72, 96, 108};
    uint8_t *p = begin(0, at.id), n = (uint8_t)strlen(us.name);
    p[0] = us.open ? 1 : 0x11, p[1] = at.abilities >> 8 & 4, p[2] = 10;
    p += 4;
    *p++ = 0, *p++ = n;
    memcpy(p, us.name, n);
    p += n;
    memcpy(p, rates, sizeof rates);
    p += sizeof rates;
    if (!us.open) p = put_rsn(p);
    radio_send(frame, (uint32_t)(p - frame), 0);
}

static void goodbye(void) {
    begin(0xc0, at.id)[0] = 3;
    radio_send(frame, 26, 0);
}

// ---- what happens when ---------------------------------------------------

static void go(int to, uint32_t ms) { state = to, limit = now_us() + ms * 1000ull; }

static void leave(void) {
    if (state >= TUNE && state <= ON) {
        if (state >= ASSOCIATE) goodbye();
        radio_left();
    }
    have_keys = 0;
}

static void fail(const char *what) {
    klog("wifi: %s", what);
    leave();
    why = what;
    fails++;
    uint32_t wait = fails > 5 ? 60 : 1u << fails;
    state = PAUSE, next_at = now_us() + wait * 1000000ull, looked = 0;
}

static void refuse(const char *what) {
    klog("wifi: %s", what);
    leave();
    why = what;
    state = REFUSED;
}

static void bad_password(void) { // a poor connection looks much the same, so once is not enough
    if (proven || ++tries < 2) return fail("the network does not accept us");
    refuse("Wrong password");
}

void join_lost(const char *what) { if (state >= TUNE && state <= ON) fail(what); }

static void start(void) { state = FIND, fails = tries = looked = 0, next_at = 0; }

static void need_address(void) {
    static const uint8_t none[6];
    if (!equal(mac, none, 6)) return;
    random(mac, 6);
    mac[0] = (uint8_t)((mac[0] & 0xfc) | 2); // made up by us, not a maker's number
}

void store_loaded(void) { // the saves are there
    Saved s;
    if (state == NONE && plat_load("network", &s, sizeof s) && s.name[0] && !s.name[32]) {
        us = s, proven = 1;
        memcpy(mac, us.mac, 6);
        radio_look(0);
        start();
    }
    need_address();
}

void plat_join(const char *name, const char *password) {
    int had = proven;
    leave();
    memset(&us, 0, sizeof us);
    state = NONE, proven = 0;
    if (!name[0]) {
        klog("wifi: network forgotten");
        if (had) plat_save("network", &us, sizeof us);
        return;
    }
    memcpy(us.name, name, strlen(name) < 32 ? strlen(name) : 32);
    memcpy(us.mac, mac, 6);
    us.open = !password;
    radio_look(0);
    start();
    if (password) pass_begin(&pass, password, us.name), state = HASH;
}

const char *plat_network(int *joined) { return *joined = state == ON, us.name; }
int join_busy(void) { return state >= TUNE && state <= SETTLE; }

const char *join_state(void) {
    switch (state) {
    case NONE: return 0;
    case REFUSED: return why;
    case ON: return "Connected";
    case KEYS: return "Checking the password";
    case PAUSE: return "No connection, trying again soon";
    default: return "Joining";
    }
}

// ---- the keys ------------------------------------------------------------

enum { SIGN = 0, UNWRAP = 16, TRAFFIC = 32 };
enum { K_INFO = 5, K_REPLAY = 9, K_NONCE = 17, K_MIC = 81, K_LEN = 97, K_DATA = 99 };
enum { PAIR = 8, INSTALL = 0x40, ACK = 0x80, SIGNED = 0x100, SECURE = 0x200, WRAPPED = 0x1000 };
static const uint8_t link[8] = {0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e};

static void make_keys(void) {
    uint8_t d[76];
    const uint8_t *a = at.id, *b = mac, *x = anonce, *y = snonce, *t;
    int i = 0;
    while (i < 5 && a[i] == b[i]) i++;
    if (a[i] > b[i]) t = a, a = b, b = t;
    for (i = 0; i < 31 && x[i] == y[i];) i++;
    if (x[i] > y[i]) t = x, x = y, y = t;
    memcpy(d, a, 6), memcpy(d + 6, b, 6), memcpy(d + 12, x, 32), memcpy(d + 44, y, 32);
    prf(us.key, 32, "Pairwise key expansion", d, sizeof d, keys, sizeof keys);
}

static void sign(uint8_t *e, uint32_t n, uint8_t mic[20]) { // over the message with nothing where the signature goes
    Hmac h;
    memset(e + K_MIC, 0, 16);
    hmac_key(&h, keys + SIGN, 16);
    hmac_sha1(&h, e, n, mic);
}

static void reply(int info, const uint8_t *count, int locked) {
    uint8_t *p = begin(8, at.id), *e = p + 8, mic[20];
    uint32_t n = K_DATA;
    memcpy(p, link, 8);
    e[0] = 1, e[1] = 3, e[4] = 2;
    e[K_INFO] = (uint8_t)(info >> 8), e[K_INFO + 1] = (uint8_t)info;
    memcpy(e + K_REPLAY, count, 8);
    if (info == (PAIR | SIGNED | 2)) { // the second message: our random number, and what we asked for
        memcpy(e + K_NONCE, snonce, 32);
        n = (uint32_t)(put_rsn(e + K_DATA) - e);
        e[K_LEN + 1] = (uint8_t)(n - K_DATA);
    }
    e[2] = (uint8_t)((n - 4) >> 8), e[3] = (uint8_t)(n - 4);
    sign(e, n, mic);
    memcpy(e + K_MIC, mic, 16);
    radio_send(frame, 24 + 8 + n, locked);
}

static int newer(const uint8_t *a, const uint8_t *b) {
    int i = 0;
    while (i < 7 && a[i] == b[i]) i++;
    return a[i] > b[i];
}

// The key for what goes to everyone, among other things in the unwrapped list. first: also check
// that the network describes itself as it did in the open, or someone is pretending.
static int take_group_key(const uint8_t *d, uint32_t n, int first) {
    static const uint8_t mark[4] = {0, 0x0f, 0xac, 1};
    int found = 0, matches = !first;
    for (uint32_t i = 0; i + 2 <= n && i + 2 + d[i + 1] <= n && d[i]; i += 2 + d[i + 1]) {
        const uint8_t *b = d + i + 2;
        uint32_t len = d[i + 1];
        if (d[i] == 48 && len == at.rsn[1] && equal(d + i, at.rsn, len + 2)) matches = 1;
        if (d[i] == 0xdd && (len == 6 + 16 || len == 6 + 32) && equal(b, mark, 4) && !found) {
            found = 1;
            if ((at.rsn[7] == 4) != (len == 6 + 16)) return 0;
            if (matches) radio_key(1, b[4] & 3, b + 6, (int)len - 6);
            else found = 0;
        }
    }
    return found && matches;
}

static void on_keys(const uint8_t *f, uint32_t n, int locked) {
    static uint8_t e[400], d[400];
    if (us.open || n < K_DATA || n > sizeof e) return;
    memcpy(e, f, n);
    uint32_t info = (uint32_t)e[K_INFO] << 8 | e[K_INFO + 1], len = (uint32_t)e[K_LEN] << 8 | e[K_LEN + 1];
    uint32_t whole = 4 + ((uint32_t)e[2] << 8 | e[3]);
    if (e[1] != 3 || e[4] != 2 || !(info & ACK) || (info & 7) != 2 || whole > n || K_DATA + len > whole) return;
    if (!(info & SIGNED)) { // the first message: its random number
        if (!(info & PAIR) || state != KEYS) return;
        if (++m1s > 3) return bad_password(); // it keeps starting over: our answer was wrong
        memcpy(anonce, e + K_NONCE, 32);
        make_keys();
        return reply(PAIR | SIGNED | 2, e + K_REPLAY, 0);
    }
    if (!m1s) return;
    uint8_t mic[16], check[20];
    memcpy(mic, e + K_MIC, 16);
    sign(e, whole, check);
    if (!equal(mic, check, 16)) return klog("wifi: a key message with a wrong signature");
    if (!newer(e + K_REPLAY, replay) || !(info & SECURE)) return;
    if (info & PAIR) { // the third: it knows the password too, and here is the key for everyone
        if (!equal(e + K_NONCE, anonce, 32) || !(info & INSTALL)) return;
        if (have_keys) { // it missed our answer. Never put the same keys in again: that would undo their protection
            memcpy(replay, e + K_REPLAY, 8);
            return reply(PAIR | SIGNED | SECURE | 2, e + K_REPLAY, locked);
        }
        if (state != KEYS || !(info & WRAPPED) || len > sizeof d || !aes_unwrap(keys + UNWRAP, e + K_DATA, len, d)) return;
        memcpy(replay, e + K_REPLAY, 8);
        reply(PAIR | SIGNED | SECURE | 2, e + K_REPLAY, 0);
        radio_key(0, 0, keys + TRAFFIC, 16);
        have_keys = 1;
        if (!take_group_key(d, len - 8, 1)) return fail("the network's keys do not add up");
        go(SETTLE, 3000);
    } else if (state == ON && locked && info & WRAPPED && len <= sizeof d && aes_unwrap(keys + UNWRAP, e + K_DATA, len, d)) {
        memcpy(replay, e + K_REPLAY, 8);
        if (!take_group_key(d, len - 8, 0)) return;
        reply(SIGNED | SECURE | 2, e + K_REPLAY, 1);
        klog("wifi: new key for the group");
    }
}

// ---- is anyone there -----------------------------------------------------
// Asks the router for an address the way every device does, without taking it: proof that traffic
// passes both ways. The start of a real network connection.

static uint32_t asked;

static void ask_address(void) {
    static const uint8_t all[6] = {255, 255, 255, 255, 255, 255};
    enum { UDP = 8 + 240 + 4 };
    uint8_t *p = begin(8, all);
    memcpy(p, link, 6), p[6] = 8, p[7] = 0;
    uint8_t *ip = p + 8, *u = ip + 20, *b = u + 8;
    ip[0] = 0x45, ip[3] = (uint8_t)(20 + UDP), ip[2] = (20 + UDP) >> 8, ip[8] = 64, ip[9] = 17;
    memset(ip + 16, 255, 4);
    uint32_t sum = 0;
    for (int i = 0; i < 20; i += 2) sum += (uint32_t)ip[i] << 8 | ip[i + 1];
    sum = (sum & 0xffff) + (sum >> 16), sum = ~(sum + (sum >> 16));
    ip[10] = (uint8_t)(sum >> 8), ip[11] = (uint8_t)sum;
    u[1] = 68, u[3] = 67, u[4] = UDP >> 8, u[5] = (uint8_t)UDP;
    if (!asked) random((uint8_t *)&asked, 4), asked |= 1;
    b[0] = 1, b[1] = 1, b[2] = 6, b[10] = 0x80; // answer to everyone: we have no address yet
    memcpy(b + 4, &asked, 4), memcpy(b + 28, mac, 6);
    b[236] = 99, b[237] = 130, b[238] = 83, b[239] = 99;
    b[240] = 53, b[241] = 1, b[242] = 1, b[243] = 255;
    radio_send(frame, 24 + 8 + 20 + UDP, !us.open);
}

static void on_packet(const uint8_t *ip, uint32_t n) {
    if (n < 20 + 8 + 240 || ip[0] >> 4 != 4 || ip[9] != 17) return;
    uint32_t h = (ip[0] & 15) * 4u;
    const uint8_t *u = ip + h, *b = u + 8;
    if (h < 20 || h + 8 + 240 > n || u[2] || u[3] != 68 || b[0] != 2 || !asked || !equal(b + 4, &asked, 4)) return;
    klog("wifi: the router answers and offers %d.%d.%d.%d", b[16], b[17], b[18], b[19]);
    asked = 0;
}

// ---- in and out ----------------------------------------------------------

void join_beacon(void) { heard_at = now_us(); }

void join_sent(int ok) {
    if (state != ON) return;
    if (ok) silent = 0;
    else if (++silent >= 5) fail("the network no longer hears us");
}

void join_heard(const uint8_t *f, uint32_t n) {
    stir(f, n);
    if (n < 24 || state < TUNE || state > ON || !equal(f + 10, at.id, 6)) return;
    int mine = equal(f + 4, mac, 6), locked = f[1] >> 6 & 1;
    if (!mine && !(f[4] & 1)) return;
    const uint8_t *b = f + 24;
    if (f[0] == 0xb0 && mine && state == LOGIN && n >= 30 && b[2] == 2) {
        if (b[4] | b[5]) return klog("wifi: login refused, reason %d", b[4] | b[5] << 8), fail("the network turns us away");
        ask_to_join();
        go(ASSOCIATE, 500);
    } else if ((f[0] == 0x10 || f[0] == 0x30) && mine && state == ASSOCIATE && n >= 30) {
        if (b[2] | b[3]) return klog("wifi: joining refused, reason %d", b[2] | b[3] << 8), fail("the network turns us away");
        radio_joined((b[4] | b[5] << 8) & 0x3fff);
        m1s = 0;
        memset(replay, 0, 8);
        random(snonce, 32);
        go(us.open ? SETTLE : KEYS, us.open ? 3000 : 8000);
    } else if ((f[0] == 0xc0 || f[0] == 0xa0) && n >= 26 && state > TUNE) {
        klog("wifi: sent away, reason %d", b[0] | b[1] << 8);
        if (state == KEYS && m1s) bad_password();
        else fail("the network sent us away");
    } else if ((f[0] & 0x0f) == 8 && !(f[0] & 0x40) && (f[1] & 3) == 2) { // data, not an empty frame
        uint32_t head = f[0] & 0x80 ? 26 : 24, tail = 0;
        if (locked) head += 8, tail = 8; // the chip has unlocked it but leaves the wrapping on
        if (n < head + tail + 8) return;
        const uint8_t *p = f + head;
        n -= head + tail;
        if (p[0] != 0xaa || p[1] != 0xaa || p[2] != 3) {
            if (!unreadable++) klog("wifi: cannot read %x %x", p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3], f[0] << 8 | f[1]);
            return;
        }
        if (p[6] == 0x88 && p[7] == 0x8e && mine) return on_keys(p + 8, n - 8, locked);
        if (state != ON || (!locked && !us.open)) return; // nothing else counts unlocked
        readable++;
        if (p[6] == 8 && p[7] == 0) on_packet(p + 8, n - 8);
    }
}

void join_poll(void) {
    uint64_t t = now_us();
    if (state == HASH) {
        if (!pass_step(&pass, 64)) return;
        memcpy(us.key, pass.out, 32);
        memset(&pass, 0, sizeof pass);
        state = FIND;
    }
    int r = radio();
    if (r != RADIO_OFF) need_address();
    if (state == NONE || state == REFUSED) return;
    if (r == RADIO_BROKEN || r == RADIO_OFF) {
        if (state > FIND) state = FIND, have_keys = 0;
        return;
    }
    const Station *s;
    switch (state) {
    case FIND:
        if (r != RADIO_READY) return;
        s = radio_find(us.name);
        if (!s && looked++ < 2) return radio_look(1);
        if (!s) return fail("the network is out of reach");
        if (s->kind != (us.open ? NET_OPEN : NET_LOCKED)) return refuse("This network needs something we cannot do");
        at = *s;
        tries = proven ? 0 : tries;
        radio_tune(&at);
        go(TUNE, 5000);
        return;
    case TUNE:
        if (r == RADIO_READY) klog("wifi: joining on channel %d, signal %d", at.channel, at.signal), say_hello(), go(LOGIN, 400), looked = 0;
        else if (t > limit) fail("tuning did not work");
        return;
    case LOGIN:
    case ASSOCIATE:
        if (t <= limit) return;
        if (++looked > 4) return fail(state == LOGIN ? "no answer to our hello" : "no answer to our wish to join");
        if (state == LOGIN) say_hello();
        else ask_to_join();
        limit = t + 400000;
        return;
    case KEYS:
        if (t > limit) bad_password();
        return;
    case SETTLE:
        if (r != RADIO_READY) {
            if (t > limit) fail("the keys did not go in");
            return;
        }
        state = ON, fails = tries = 0, silent = readable = unreadable = asked = 0;
        joined_at = heard_at = t, alive_at = t + 1000000;
        klog("wifi: connected");
        if (!proven) proven = 1, plat_save("network", &us, sizeof us);
        ask_address();
        return;
    case ON:
        if (t - heard_at > 8000000) return fail("the network has gone quiet");
        if (t < alive_at) return;
        if (asked && t - joined_at < 12000000) ask_address(), alive_at = t + 3000000;
        else begin(0x48, at.id), radio_send(frame, 24, 0), alive_at = t + 20000000; // an empty frame: still here
        return;
    case PAUSE:
        if (t >= next_at) state = FIND;
        return;
    }
}

static char *add(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return *p = 0, p;
}

static char *add_number(char *p, uint32_t v) {
    char t[12];
    int n = 0;
    do t[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) *p++ = t[--n];
    return *p = 0, p;
}

void join_report(char *p) {
    const char *s = join_state();
    p = add(p, s ? s : "no network chosen");
    if (state == PAUSE) p = add(add(p, ": "), why);
    if (state == ON) {
        p = add_number(add(p, " for "), (uint32_t)((now_us() - joined_at) / 1000000));
        p = add_number(add(p, " s, packets read "), readable);
        p = add_number(add(p, ", not readable "), unreadable);
    }
    add(p, "\n");
}
