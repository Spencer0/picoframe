// SPDX-License-Identifier: GPL-2.0-only
// The Wi-Fi chip, a Rockchip RK915 on the second SD controller. Written after the maker's own
// driver for Linux (https://github.com/stolen/rk915, GPL-2.0): what to say to the chip, in which
// order and with which waits comes from there.
//
// The chip forgets its program whenever power is off. We switch it on, find it on the bus, send
// the program, then talk in messages: a header, a number for what it is, and the rest.
// Everything happens a little at a time, so touch never waits for more than a few milliseconds.
#include "wifi.h"
#include "../core/crypto.h"

enum { SD = 0x10218000, CTRL = SD, PWREN = SD + 4, CLKDIV = SD + 8, CLKSRC = SD + 0xc, CLKENA = SD + 0x10, TMOUT = SD + 0x14,
       CTYPE = SD + 0x18, BLKSIZ = SD + 0x1c, BYTCNT = SD + 0x20, INTMASK = SD + 0x24, CMDARG = SD + 0x28, CMD = SD + 0x2c,
       RESP0 = SD + 0x30, EVENTS = SD + 0x44, STATUS = SD + 0x48, FIFOTH = SD + 0x4c, VERID = SD + 0x6c, BMOD = SD + 0x80,
       FIFO = SD + 0x200, FIFO_WORDS = 256 };
enum { DONE = 4, DATA_OVER = 8, NO_ANSWER = 0x1142, DATA_ERROR = 0xba80, BUSY = 1 << 9 };
enum { ANSWER = 1 << 6, CHECKED = 1 << 8, DATA = 1 << 9, WRITE = 1 << 10, WAIT = 1 << 13, WAKE = 1 << 15 }; // with a command
#define GO 0xa0000000u
enum { GPIO1 = 0x20080000, POWER = 1 << 8, CALLS = 1 << 17 }; // its power switch, and on GPIO2: it has something for us

// What the chip shows in function 1
enum { R_LENGTH = 2, R_NOTIFY = 17, R_PATCH = 18, R_CALL = 32, R_WRITING = 35, R_STATE = 64, START_AT = 0x10000 };
enum { WAIT_PATCH = 2, CHIP_READY = 5 };

enum { FW = 48056, PATCH = 16716, RADIO = 369 };
extern const uint8_t wifi_fw[FW + PATCH + RADIO];

// ---- the bus -------------------------------------------------------------

static uint32_t answer;
static int failed; // set by anything that goes wrong, looked at once per step

static void change(uint32_t reg, uint32_t mask, uint32_t bits) { wr(reg, mask << 16 | bits); }

static int until(uint32_t reg, uint32_t bits, int set, uint32_t us) {
    for (uint64_t t = now_us() + us; !!(rd(reg) & bits) != set;)
        if (now_us() > t) return 0;
    return 1;
}

static int ask(uint32_t cmd, uint32_t arg) {
    if (!until(CMD, 1u << 31, 0, 5000) || (cmd & DATA && !until(STATUS, BUSY, 0, 100000))) return 0;
    wr(EVENTS, 0xffffffff);
    wr(CMDARG, arg);
    dsb();
    wr(CMD, GO | cmd);
    if (!until(EVENTS, DONE, 1, 20000)) return 0;
    answer = rd(RESP0);
    return !(rd(EVENTS) & NO_ANSWER);
}

static void clock(uint32_t div) { // 12 MHz, or that divided by twice this
    const uint32_t regs[4][2] = {{CLKENA, 0}, {CLKDIV, div}, {CLKENA, 1}, {CLKSRC, 0}};
    for (int i = 0; i < 4; i++) {
        wr(regs[i][0], regs[i][1]);
        dsb();
        wr(CMD, 0x80202000);
        until(CMD, 1u << 31, 0, 5000);
    }
}

// One byte of function 0 (the bus itself) or 1 (the chip).
static int byte(int fn, uint32_t at, int value) { // value -1 reads
    uint32_t arg = (uint32_t)fn << 28 | at << 9 | (value >= 0 ? 1u << 31 | (uint32_t)value : 0);
    if (ask(52 | ANSWER | CHECKED | WAIT, arg) && !(answer & 0xcb00)) return (int)(answer & 255);
    if (!failed++) klog("wifi: %s %x of function %d failed, events %x answer %x", value < 0 ? "reading" : "writing", at, fn, rd(EVENTS), answer);
    return -1;
}

static int move(int write, uint32_t at, void *data, uint32_t n) {
    uint32_t *p = data;
    n = (n + 3) & ~3u;
    while (n) {
        uint32_t blocks = n > 512 ? n / 512 : 0, size = blocks ? blocks * 512 : n, left = size / 4;
        wr(CTRL, rd(CTRL) | 2); // empty the buffer
        until(CTRL, 2, 0, 1000);
        wr(BLKSIZ, blocks ? 512 : size);
        wr(BYTCNT, size);
        int ok = ask(53 | ANSWER | CHECKED | WAIT | DATA | (write ? WRITE : 0),
                     (uint32_t)write << 31 | 1 << 28 | (blocks ? 1 << 27 | blocks : size & 511) | 1 << 26 | at << 9) &&
                 !(answer & 0xcb00);
        uint64_t limit = now_us() + 200000;
        for (int over = 0; ok && (left || !over);) {
            uint32_t e = rd(EVENTS), held = rd(STATUS) >> 17 & 0x1fff;
            over = !!(e & DATA_OVER);
            if (e & DATA_ERROR || now_us() > limit) ok = 0;
            else if (write) for (held = FIFO_WORDS - held; held && left; held--, left--) wr(FIFO, *p++);
            else for (; held && left; held--, left--) *p++ = rd(FIFO);
        }
        if (!ok) {
            if (!failed++) klog("wifi: %s %u bytes at %x failed with %u left, events %x answer %x status %x", write ? "sending" : "fetching",
                                size, at, left * 4, rd(EVENTS), answer, rd(STATUS));
            return 0;
        }
        n -= size, at += size;
    }
    return 1;
}

static void tell(uint32_t at, int value) { // the chip picks each one up itself
    byte(1, at, value);
    for (uint64_t t = now_us() + 500000; !failed && byte(1, R_WRITING, -1) > 0;)
        if (now_us() > t && !failed++) klog("wifi: the chip did not take %d at %u", value, at);
}

// ---- messages ------------------------------------------------------------

typedef struct { uint32_t own[2], frames, payload, id, len, more; } Msg;
enum { C_RESET = 0, C_SCAN = 1, C_KEY = 4, C_FRAME = 7, C_POWER = 10, C_INTERFACE = 15, C_CHANNEL = 23, C_CONFIG = 24, C_QUEUE = 26 };
enum { E_FRAME = 0, E_SENT = 1, E_GONE = 2, E_SCANNED = 5, E_RESET = 8, E_TAKEN = 17, E_CHANNEL = 18, E_TROUBLE = 25, E_STOP = 26, E_GO_ON = 27, E_SEVERAL = 30 };

static struct __attribute__((packed, aligned(4))) {
    Msg h;
    uint8_t b[700];
} out;
static uint32_t in[(33 * 1024) / 4];
static uint32_t next_len, frames, messages;

static void send(uint32_t id, uint32_t len) { // len: of what follows the header
    out.h = (Msg){{0, 0}, 0xffff, 0, id, sizeof(Msg) + len, 0};
    move(1, 0, &out, sizeof(Msg) + len);
}

static uint8_t *put32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) *p++ = (uint8_t)(v >> i * 8);
    return p;
}

// Settings, by their bit
enum { S_RATES = 0, S_SLOT = 1, S_NUMBER = 5, S_ABILITIES = 6, S_NETWORK = 9, S_BEACONS = 10, S_INTERVAL = 11, S_DTIM = 12, S_JOINED = 14, S_CHANNEL = 15 };
typedef struct { uint8_t key[32], group, index, len, off; } Key;
typedef struct { uint32_t len, locked; uint8_t b[640]; } Frame;
static Station ours;    // the network we are tuned to
static uint64_t packet; // counts what we lock with the current key; must never repeat

static uint32_t longest; // the most one step has kept everything else waiting, and which
static int longest_in, was_in;
uint8_t mac[6]; // made up in join.c, and kept with the network

static void send_reset(void) {
    uint8_t *p = out.b;
    memset(out.b, 0, sizeof out.b);
    p = put32(p, 0x50) + 8;                   // measure the radio, with what the factory stored
    memcpy(p, wifi_fw + FW + PATCH, RADIO);
    p += RADIO + 4 + 120;                     // no scanning in the background
    *p++ = 1;                                 // one antenna's worth of data
    p = put32(p, 0x494d47);
    p = put32(p, 0x10);
    p = put32(p, 1);
    p = put32(p, 0x01b50052);
    p = put32(p, 0x017901b5);
    send(C_RESET, (uint32_t)(p - out.b));
}

static void send_interface(void) {
    uint8_t *p = put32(put32(put32(out.b, 1), 0), 0);
    memcpy(p, mac, 6);
    send(C_INTERFACE, 18);
}

static void send_channel(uint32_t n) {
    put32(put32(put32(put32(put32(out.b, 0), n), n), 0), 0);
    send(C_CHANNEL, 20);
}

// One setting of our connection. The chip looks only at the field its bit names.
static void send_config(int bit, uint32_t value) {
    static const uint8_t field[16] = {0, 4, 0, 0, 12, 16, 20, 24, 28, 51, 32, 37, 36, 57, 58, 59};
    memset(out.b, 0, 60);
    put32(out.b, 1u << bit);
    if (bit == S_NETWORK) memcpy(out.b + 51, ours.id, 6);
    else if (bit == S_RATES) put32(out.b + 4, value);
    else if (bit == S_SLOT) put32(out.b + 8, value);
    else if (bit == S_DTIM || bit >= 13) out.b[field[bit]] = (uint8_t)value;
    else put32(out.b + field[bit], value);
    memcpy(out.b + 45, mac, 6);
    send(C_CONFIG, 60);
}

static void send_queue(uint32_t n) { // how eagerly each of the four queues takes its turn: all as usual
    uint8_t *p = put32(put32(put32(put32(put32(put32(put32(out.b, n), 2), 0), 15), 1023), 0), 0);
    memcpy(p, mac, 6);
    send(C_QUEUE, 34);
}

static void send_key(const Key *k) {
    memset(out.b, 0, 72);
    uint8_t *p = put32(put32(put32(put32(out.b, 0), k->off), k->group), k->len == 32 ? 2 : 3); // TKIP or AES
    p = put32(put32(put32(p, k->index), k->len), 6);
    memcpy(p, ours.id, 6), memcpy(p + 6, k->key, 32);
    send(C_KEY, 72);
}

// A frame goes in two parts: what to do with it, then the frame itself.
static void send_frame(Frame *f) {
    static uint32_t sequence;
    enum { SIZE = 517 - 28, BLOCK = 3, HEAD = 24 }; // BLOCK: which of the chip's places for frames
    uint8_t *p = out.b, *b = f->b;
    uint32_t len = f->len, head = HEAD;
    if (f->locked) { // room for the packet number the encryption counts with; the chip does the rest
        for (uint32_t i = len; i-- > HEAD;) b[i + 8] = b[i];
        packet++;
        for (int i = 0; i < 6; i++) b[HEAD + (i < 2 ? i : i + 2)] = (uint8_t)(packet >> i * 8);
        b[HEAD + 2] = 0, b[HEAD + 3] = 0x20;
        b[1] |= 0x40;
        len += 8, head += 8;
    }
    sequence += 16;
    b[22] = (uint8_t)sequence, b[23] = (uint8_t)(sequence >> 8);
    memset(p, 0, SIZE);
    p[1] = 3;                 // the most urgent queue
    put32(p + 2, BLOCK), put32(p + 6, 1), put32(p + 10, len);
    p[83] = 1;                // one rate, five tries
    p[88] = 1, p[92] = 5, p[96] = (uint8_t)(ours.lowest ? ours.lowest : 2), p[104] = 1;
    p[111] = (uint8_t)f->locked;
    put32(p + 112, head);
    memcpy(p + 117, b, head);
    memcpy(p + 233, b + 22, 2);
    if (f->locked) memcpy(p + 237, b + HEAD, 8);
    out.h = (Msg){{0, 0}, 3 << 16 | BLOCK, 0, C_FRAME, sizeof(Msg) + SIZE, 0};
    if (move(1, 0, &out, sizeof(Msg) + SIZE)) move(1, 0, b, len);
}

static void send_scan(void) {
    static const uint8_t rates[16] = {1, 8, 2, 4, 11, 22, 12, 18, 24, 36, 50, 4, 48, 72, 96, 108};
    enum { CHANNELS = 13 };
    memset(out.b, 0, sizeof out.b);
    uint8_t *p = put32(put32(put32(put32(out.b, 0), 1), CHANNELS), 1); // one name: any
    for (int i = 0; i < CHANNELS; i++) p[i] = (uint8_t)(i + 1), p[50 + i] = 20, p[100 + i] = i < 11; // 12 and 13: only listen
    p = put32(put32(p + 150 + 36, 0), sizeof rates);
    memcpy(p, rates, sizeof rates);
    send(C_SCAN, (uint32_t)(p + sizeof rates - out.b));
}

// ---- the networks nearby -------------------------------------------------

static int tuned; // to ours
static int memcmp6(const uint8_t *a, const uint8_t *b) { return !equal(a, b, 6); }
static Station nets[48];
static int net_count, looks; // a network stays until it is missed in two looks around

// 2.4 GHz networks list their rates in 500 kbit/s; the top bit marks what everyone must know.
static void on_rates(Station *x, const uint8_t *r, uint32_t n) {
    static const uint8_t all[12] = {2, 4, 11, 22, 12, 18, 24, 36, 48, 72, 96, 108};
    for (uint32_t i = 0; i < n; i++) {
        if (!(r[i] & 0x80)) continue;
        for (int k = 0; k < 12; k++) if ((r[i] & 0x7f) == all[k]) {
            x->basic |= (uint16_t)(1 << k);
            if (!x->lowest || all[k] < x->lowest) x->lowest = all[k];
        }
    }
}

// Can we join it with a password? r: its description of how it wants to be spoken to.
static int kind_of(const uint8_t *r, uint32_t n) {
    #define SUITE(i, k) ((i) + 4 <= n && !r[i] && r[(i) + 1] == 0x0f && r[(i) + 2] == 0xac && r[(i) + 3] == (k))
    if (n < 8 || r[0] != 1 || !(SUITE(2, 4) || SUITE(2, 2))) return NET_OTHER;
    int aes = 0, password = 0;
    uint32_t i = 8, count = r[6];
    for (; count && i + 4 <= n; count--, i += 4) aes |= SUITE(i, 4);
    if (i + 2 > n) return NET_OTHER;
    for (count = r[i], i += 2; count && i + 4 <= n; count--, i += 4) password |= SUITE(i, 2);
    return aes && password && !(i < n && r[i] & 0x40) ? NET_LOCKED : NET_OTHER; // 0x40: insists on protected management
    #undef SUITE
}

static void on_beacon(const uint8_t *f, uint32_t n, int signal, int channel) {
    if (n < 36) return;
    Station x = {.channel = (uint8_t)channel, .signal = signal, .seen = looks, .kind = f[34] & 0x10 ? NET_OTHER : NET_OPEN,
                 .interval = (uint16_t)(f[32] | f[33] << 8), .abilities = (uint16_t)(f[34] | f[35] << 8), .dtim = 1};
    memcpy(x.id, f + 16, 6);
    for (uint32_t i = 36; i + 2 <= n && i + 2 + f[i + 1] <= n; i += 2 + f[i + 1]) {
        if (f[i] == 0 && f[i + 1] <= 32) memcpy(x.name, f + i + 2, f[i + 1]);
        if (f[i] == 3 && f[i + 1] == 1) x.channel = f[i + 2];
        if (f[i] == 1 || f[i] == 50) on_rates(&x, f + i + 2, f[i + 1]);
        if (f[i] == 5 && f[i + 1] >= 4) x.dtim = f[i + 3];
        if (f[i] == 48 && f[i + 1] <= sizeof x.rsn - 2) memcpy(x.rsn, f + i, f[i + 1] + 2u), x.kind = (uint8_t)kind_of(f + i + 2, f[i + 1]);
    }
    int k = 0;
    while (k < net_count && memcmp6(nets[k].id, x.id)) k++;
    if (k == (int)(sizeof nets / sizeof *nets)) return;
    if (k < net_count && !x.name[0]) memcpy(x.name, nets[k].name, sizeof x.name);
    nets[k] = x;
    if (k == net_count) net_count++;
}

// ---- start to finish -----------------------------------------------------

enum { OFF, POWER_ON, FIND, SETUP, PROGRAM, CHECK, START, WAKING, SEND_PATCH, PATCHED, RUN, BROKEN };
static int state = OFF, tries, scanning;
static uint32_t at, card;
static uint64_t next_at, limit, began, sent_at;
// What to do, in order. Each waits until the chip is done with the one before.
enum { D_RESET, D_POWER, D_INTERFACE, D_CHANNEL, D_SCAN, D_QUEUE, D_KEY, D_FRAME, D_CONFIG }; // D_CONFIG plus a setting
enum { TODO = 40, FRAMES = 6 };
static struct { uint8_t what; uint32_t value; } todo[TODO];
static uint32_t todo_n, todo_i; // both only count up
static int waiting, held, doing;
static Frame out_frames[FRAMES];
static Key out_keys[4];
static uint32_t frame_n, frame_gone, key_n;
static uint32_t chunk[1024];

static void queue(int what, uint32_t value) {
    if (todo_n - todo_i == TODO) return klog("wifi: too much to do");
    todo[todo_n % TODO].what = (uint8_t)what, todo[todo_n % TODO].value = value;
    todo_n++;
}

static void broken(const char *why) {
    klog("wifi: %s", why);
    tuned = 0;
    join_lost("the chip stopped");
    todo_i = todo_n, frame_gone = frame_n;
    if (state >= POWER_ON) wr(GPIO1, rd(GPIO1) & ~(uint32_t)POWER);
    if (++tries < 3) state = POWER_ON, at = 0, next_at = now_us() + 500000;
    else state = BROKEN, klog("wifi: given up");
}

static void on_message(uint8_t *m, uint32_t len) {
    Msg h;
    memcpy(&h, m, sizeof h);
    messages++;
    switch (h.id & 0xffff) {
    case E_FRAME: {
        const uint8_t *f = m + h.len;
        frames++;
        if (h.len < 68 || h.len > len) return;
        if (h.more) f -= 2; // some come two bytes early
        if (f[0] == 0x80 || f[0] == 0x50) return on_beacon(f, len - h.len, (int8_t)m[33], m[49]); // beacons, and answers to our question
        if (!m[34]) join_heard(f, len - h.len);
        return;
    }
    case E_RESET:
        m[sizeof(Msg) + 29] = 0;
        klog("wifi: running after %u ms, version %s %s", (uint32_t)(now_us() - began) / 1000, m + sizeof(Msg), m + sizeof(Msg) + 6);
        waiting = 0;
        return;
    case E_TAKEN:
        if (doing != D_FRAME && doing != D_CHANNEL) waiting = 0;
        return;
    case E_SENT:
        if (doing != D_FRAME || !waiting) return;
        waiting = 0;
        return join_sent(!m[29]);
    case E_GONE:
        klog("wifi: the chip reports a loss, reason %d", m[32]);
        if (m[32] == 3) join_lost("the chip lost the network"); // the others are news we get as frames too
        return;
    case E_SCANNED:
        scanning = 0;
        if (tuned) queue(D_CHANNEL, ours.channel), queue(D_CONFIG + S_BEACONS, 1);
        for (int i = 0; i < net_count; i++) if (nets[i].seen < looks - 1) nets[i--] = nets[--net_count];
        klog("wifi: %d networks nearby, %u messages, longest step %u us in state %d", net_count, messages, longest, longest_in);
        longest = 0;
#if TEST == 10
        klog("%s", wifi_report(0));
#endif
        return;
    case E_TROUBLE: return broken("the chip reports trouble");
    case E_STOP: held = 1; return;
    case E_GO_ON: held = 0; return;
    case E_CHANNEL:
        if (doing == D_CHANNEL) waiting = 0;
        return;
    default: klog("wifi: message %u, %u bytes", h.id, len);
    }
}

static void receive(void) {
    uint32_t n = next_len ? next_len : (uint32_t)byte(1, R_LENGTH, -1) | (uint32_t)byte(1, R_LENGTH + 1, -1) << 8;
    if (failed || n < sizeof(Msg) || n > sizeof in) {
        if (!failed) klog("wifi: called us with %u bytes", n);
        next_len = 0;
        if (!failed) byte(1, R_CALL, 2), tell(R_NOTIFY, 1);
        return;
    }
    if (!move(0, 0, in, n)) return;
    uint8_t *m = (uint8_t *)in;
    uint32_t used = 0, count = 1;
    uint16_t lens[16] = {0};
    Msg h;
    memcpy(&h, m, sizeof h);
    if (h.id == E_SEVERAL && h.own[0] == 0x3412ccff) {
        memcpy(&count, m + sizeof(Msg), 4);
        memcpy(lens, m + sizeof(Msg) + 4, sizeof lens);
        used = 64;
        if (count > 16) count = 16;
    }
    for (uint32_t i = 0; i < count && used + sizeof(Msg) <= n; i++) {
        memcpy(&h, m + used, sizeof h);
        next_len = h.len >> 16; // how much comes in the next go
        h.len &= 0xffff;
        memcpy(m + used + 20, &h.len, 4);
        if (h.len < sizeof(Msg) || h.len + h.payload > n - used) {
            klog("wifi: message %u does not fit: %u and %u bytes at %u of %u", h.id, h.len, h.payload, used, n);
            next_len = 0;
            break;
        }
        on_message(m + used, h.len + h.payload);
        used += lens[i];
    }
    if (!next_len && state == RUN) byte(1, R_CALL, 2), tell(R_NOTIFY, 1);
}

static void run_step(void) {
    static int was;
    int calls = !!(rd(GPIO2 + 0x50) & CALLS);
    if (next_len || (rd(GPIO2 + 0x44) & CALLS) || (calls && !was)) {
        wr(GPIO2 + 0x4c, CALLS);
        was = calls;
        return receive();
    }
    was = calls;
    if (waiting && now_us() - sent_at > (doing == D_RESET ? 3000000u : 500000u)) {
        klog("wifi: no answer to %d", doing);
        waiting = 0;
        if (doing == D_RESET) return broken("it did not start");
        if (doing == D_FRAME) join_sent(0);
    }
    if (waiting || held || todo_i == todo_n) return;
    doing = todo[todo_i % TODO].what;
    uint32_t v = todo[todo_i % TODO].value;
    todo_i++;
    sent_at = now_us(), waiting = 1;
    switch (doing) {
    case D_RESET: tell(R_NOTIFY, 3), send_reset(); break;
    case D_POWER: put32(put32(out.b, 0), 20), send(C_POWER, 8); break;
    case D_INTERFACE: send_interface(); break;
    case D_CHANNEL: send_channel(v); break;
    case D_SCAN: send_scan(); break;
    case D_QUEUE: send_queue(v); break;
    case D_KEY: send_key(&out_keys[v]); break;
    case D_FRAME: send_frame(&out_frames[v]), frame_gone++; break;
    default: send_config(doing - D_CONFIG, v);
    }
}

static int find_chip(void) { // the usual way to wake anything on an SD bus
    change(CRU + 0xe4, 1 << 11, 0);      // the controller's clocks
    change(CRU + 0xd8, 1 << 13, 0);
    change(CRU + 0x74, 0xff, 3 << 6);    // straight from the 24 MHz crystal
    change(CRU + 0x124, 1 << 2, 1 << 2); // and a reset
    dsb();
    wait_us(20);
    change(CRU + 0x124, 1 << 2, 0);
    change(GRF + 0xa8, 3 << 6, 2 << 6);  // its pins: command, clock, four for data
    change(GRF + 0xb8, 0xf3f, 0xa2a);
    change(GRF + 0xb4, 3 << 12, 1 << 12);
    dsb();
    wait_us(20);
    wr(CTRL, 7);
    if (!until(CTRL, 7, 0, 1000)) return 0;
    klog("wifi: controller %x", rd(VERID));
    if ((rd(VERID) & 0xffff) != 0x270a) return 0;
    wr(INTMASK, 0);
    wr(BMOD, 0);
    wr(TMOUT, 0xffffffff);
    wr(FIFOTH, 127 << 16 | 128);
    wr(CTYPE, 0);
    wr(PWREN, 1);
    clock(15); // 400 kHz
    wait_us(1000);
    ask(0 | WAKE, 0);
    wait_us(1000);
    if (!ask(5 | ANSWER, 0)) return 0;
    uint32_t volts = answer & 0xffff00;
    klog("wifi: something answers, %x", answer);
    uint64_t t = now_us();
    do {
        if (!ask(5 | ANSWER, volts & 0x300000 ? volts & 0x300000 : volts) || now_us() - t > 1000000) return 0;
    } while (!(answer >> 31));
    if (!ask(3 | ANSWER | CHECKED, 0)) return 0;
    card = answer & 0xffff0000;
    return ask(7 | ANSWER | CHECKED, card);
}

static void setup(void) {
    uint32_t names = (uint32_t)byte(0, 9, -1) | (uint32_t)byte(0, 10, -1) << 8 | (uint32_t)byte(0, 11, -1) << 16;
    uint32_t maker = 0, model = 0; // in a list of facts the chip keeps
    for (uint32_t i = names, k = 0; k < 16 && !failed; k++) {
        int kind = byte(0, i, -1), n = byte(0, i + 1, -1);
        if (kind == 0x20) {
            maker = (uint32_t)byte(0, i + 2, -1) | (uint32_t)byte(0, i + 3, -1) << 8;
            model = (uint32_t)byte(0, i + 4, -1) | (uint32_t)byte(0, i + 5, -1) << 8;
        }
        if (kind == 0xff || maker) break;
        i += kind ? 2 + (uint32_t)n : 1;
    }
    klog("wifi: chip %x %x, bus version %d, abilities %d, speed %d", maker, model, byte(0, 0, -1), byte(0, 8, -1), byte(0, 0x13, -1));
    if (maker != 0x296) return broken("not the chip we know");
    byte(0, 7, (byte(0, 7, -1) & ~3) | 2); // four data lines
    wr(CTYPE, 1);
    clock(0);
    byte(0, 2, byte(0, 2, -1) | 2); // switch function 1 on
    uint64_t t = now_us();
    while (!failed && !(byte(0, 3, -1) & 2))
        if (now_us() - t > 500000) return broken("function 1 stays off");
    byte(0, 4, 7);
    byte(0, 0x16, 0x80); // it calls on a pin of its own
    byte(0, 0x110, 0);   // blocks of 512
    byte(0, 0x111, 2);
    byte(1, 34, 2);
    byte(1, 33, 2);
    byte(1, R_CALL, byte(1, R_CALL, -1));
    at = 0, state = PROGRAM;
}


static void step(void) {
    uint64_t t = now_us();
    if (state == OFF || state == BROKEN || t < next_at) return;
    uint32_t n;
    switch (state) {
    case POWER_ON:
        failed = 0;
        if (!at++) { // off first: it may still run from before a restart
            if (!began) began = t;
            change(CRU + 0xf0, 1 << 10, 0);
            change(GRF + 0xbc, 3, 0);
            change(GRF + 0xd0, 3 << 2, 0);
            wr(GPIO1, rd(GPIO1) & ~(uint32_t)POWER);
            wr(GPIO1 + 4, rd(GPIO1 + 4) | POWER);
            next_at = t + 100000;
            return;
        }
        wr(GPIO1, rd(GPIO1) | POWER);
        state = FIND, next_at = t + 300000;
        return;
    case FIND:
        if (!find_chip()) klog("wifi: events %x answer %x status %x", rd(EVENTS), answer, rd(STATUS)), broken("no chip answers");
        else state = SETUP;
        return;
    case SETUP: setup(); break;
    case PROGRAM:
        n = FW - at > 4096 ? 4096 : FW - at;
        memcpy(chunk, wifi_fw + at, n);
        move(1, at, chunk, n);
        if ((at += n) == FW) at = 0, state = CHECK;
        break;
    case CHECK:
        n = FW - at > 4096 ? 4096 : FW - at;
        move(0, at, chunk, n);
        for (uint32_t i = 0; i < n && !failed; i++)
            if (((uint8_t *)chunk)[i] != wifi_fw[at + i]) {
                klog("wifi: program differs at %u: %x", at + i, chunk[i / 4]);
                failed = 1;
            }
        if ((at += n) == FW) state = START;
        break;
    case START:
        chunk[0] = 0x5a5a5a5a, chunk[1] = 4, chunk[2] = 0;
        move(1, START_AT, chunk, 12);
        state = WAKING, next_at = t + 20000, limit = t + 3000000;
        break;
    case WAKING:
    case PATCHED: {
        int s = byte(1, R_STATE, -1);
        if (state == WAKING ? s != WAIT_PATCH : s < CHIP_READY) {
            if (!failed && t > limit) klog("wifi: state %d", s), failed = 1;
            next_at = t + 10000;
            break;
        }
        klog("wifi: %s", state == WAKING ? "program accepted" : "patch accepted");
        if (state == WAKING) {
            state = SEND_PATCH, next_at = t + 50000;
            break;
        }
        tell(R_PATCH, 0), tell(R_PATCH + 1, 0);
        wr(GPIO2 + 4, rd(GPIO2 + 4) & ~(uint32_t)CALLS); // notice its calls; nothing here interrupts us
        wr(GPIO2 + 0x34, rd(GPIO2 + 0x34) | CALLS);
        wr(GPIO2 + 0x38, rd(GPIO2 + 0x38) | CALLS);
        wr(GPIO2 + 0x3c, rd(GPIO2 + 0x3c) | CALLS);
        wr(GPIO2 + 0x30, rd(GPIO2 + 0x30) | CALLS);
        wr(GPIO2 + 0x4c, CALLS);
        waiting = held = 0, next_len = 0;
        queue(D_RESET, 0), queue(D_POWER, 0), queue(D_INTERFACE, 0);
        for (uint32_t i = 0; i < 4; i++) queue(D_QUEUE, i);
        queue(D_CHANNEL, 1), queue(D_SCAN, 0);
        scanning = 1;
        state = RUN;
        break;
    }
    case SEND_PATCH:
        tell(R_PATCH, PATCH & 255), tell(R_PATCH + 1, PATCH >> 8);
        {
            static uint32_t patch[(PATCH + 3) / 4];
            memcpy(patch, wifi_fw + FW, PATCH);
            move(1, 0, patch, PATCH);
        }
        state = PATCHED, next_at = t + 10000, limit = t + 3000000;
        break;
    case RUN: run_step(); break;
    }
    if (failed && state != BROKEN && state != POWER_ON) broken("lost contact");
}

void wifi_poll(void) {
    uint64_t t = now_us();
    join_poll();
    if (state == OFF || state == BROKEN) return;
    step();
    uint32_t took = (uint32_t)(now_us() - t);
    if (took > longest) longest = took, longest_in = was_in;
    was_in = state;
}

void wifi_end(void) { // before a restart: the next kernel finds it off
    if (state != OFF) wr(GPIO1, rd(GPIO1) & ~(uint32_t)POWER);
    state = OFF;
}

// ---- for join.c ----------------------------------------------------------

int radio(void) {
    return state == OFF ? RADIO_OFF : state == BROKEN ? RADIO_BROKEN :
           state == RUN && !scanning && !waiting && todo_i == todo_n ? RADIO_READY : RADIO_BUSY;
}

void radio_look(int again) {
    if (state == OFF || state == BROKEN) state = POWER_ON, at = 0, tries = 0, began = 0, next_at = 0;
    else if (again && state == RUN && !scanning) {
        looks++, scanning = 1;
        if (tuned) queue(D_CONFIG + S_BEACONS, 0);
        queue(D_SCAN, 0);
    }
}

const Station *radio_find(const char *name) {
    const Station *best = 0;
    for (int i = 0; i < net_count; i++) {
        uint32_t n = (uint32_t)strlen(name);
        if (n == strlen((char *)nets[i].name) && equal(name, nets[i].name, n) &&
            (!best || (best->kind == NET_OTHER) > (nets[i].kind == NET_OTHER) ||
             ((best->kind == NET_OTHER) == (nets[i].kind == NET_OTHER) && nets[i].signal > best->signal))) best = &nets[i];
    }
    return best;
}

void radio_tune(const Station *s) {
    ours = *s;
    tuned = 1;
    queue(D_CHANNEL, s->channel);
    queue(D_CONFIG + S_NETWORK, 0);
    queue(D_CONFIG + S_RATES, s->basic ? s->basic : 0x153);
    queue(D_CONFIG + S_SLOT, s->abilities >> 10 & 1);
    queue(D_CONFIG + S_INTERVAL, s->interval);
    queue(D_CONFIG + S_BEACONS, 1); // only its own
}

void radio_joined(int number) {
    tries = 0;
    queue(D_CONFIG + S_JOINED, 0);
    queue(D_CONFIG + S_NUMBER, (uint32_t)number);
    queue(D_CONFIG + S_CHANNEL, ours.channel);
    queue(D_CONFIG + S_ABILITIES, ours.abilities);
    queue(D_CONFIG + S_DTIM, ours.dtim);
}

static uint8_t has_key; // bit 0 our own, the others the group's

void radio_key(int group, int index, const uint8_t *key, int len) {
    Key *k = &out_keys[key_n % 4];
    *k = (Key){.group = (uint8_t)group, .index = (uint8_t)index, .len = (uint8_t)len, .off = !key};
    if (key) memcpy(k->key, key, (size_t)len), has_key |= (uint8_t)(group ? 2 << index : 1);
    if (key && !group) packet = 0;
    queue(D_KEY, key_n++ % 4);
}

void radio_left(void) {
    if (has_key & 1) radio_key(0, 0, 0, 16);
    for (int i = 0; i < 4; i++) if (has_key & 2 << i) radio_key(1, i, 0, ours.rsn[7] == 2 ? 32 : 16);
    has_key = 0;
    queue(D_CONFIG + S_JOINED, 1); // 1 is off
    queue(D_CONFIG + S_BEACONS, 0);
    tuned = 0;
}

int radio_room(void) { return frame_n - frame_gone < FRAMES - 2 && todo_n - todo_i < TODO / 2; } // some stay free for joining

void radio_send(const uint8_t *frame, uint32_t len, int locked) {
    Frame *f = &out_frames[frame_n % FRAMES];
    if (len + 8 > sizeof f->b) return;
    f->len = len, f->locked = (uint32_t)locked;
    memcpy(f->b, frame, len);
    queue(D_FRAME, frame_n++ % FRAMES);
}

const char *plat_wifi(int again) {
    const char *s = join_state();
    if (again && !join_busy() && (again == 2 || !tuned)) radio_look(1);
    return state == BROKEN ? "The Wi-Fi chip does not answer" : scanning && state == RUN && !join_busy() ? "Looking around" : s ? s :
           state != RUN ? "Starting" : net_count ? "Pick your network" : "No networks found";
}

int plat_nets(Net *out, int max) {
    int n = 0;
    for (int i = 0; i < net_count; i++) {
        const Station *s = &nets[i];
        int k = 0;
        if (!s->name[0]) continue; // hidden
        for (; k < n; k++) {
            int c = 0;
            while (s->name[c] && (char)s->name[c] == out[k].name[c]) c++;
            if (s->name[c] == (uint8_t)out[k].name[c]) break;
        }
        if (k == max || (k < n && out[k].signal >= s->signal && out[k].kind != NET_OTHER)) continue;
        if (k == n) n++;
        for (; k && out[k - 1].signal < s->signal; k--) out[k] = out[k - 1];
        memset(&out[k], 0, sizeof *out);
        memcpy(out[k].name, s->name, 32);
        out[k].signal = (signed char)s->signal, out[k].kind = (char)s->kind;
    }
    return n;
}

// What there is to say about it, for the PC. The first time also starts it.
const char *wifi_report(int again) {
    static char text[4096];
    static const char *const names[] = {"starting", "switching on", "looking for the chip", "setting up", "sending its program", "checking its program",
                                        "starting its program", "waiting for it", "sending the patch", "waiting for the patch", "running", "not working, see the log"};
    int n = 0;
#define ADD(s) do { for (const char *q = (s); *q && n < (int)sizeof text - 2; q++) text[n++] = *q; } while (0)
    ADD(names[state]);
    ADD(scanning && state == RUN ? ", scanning\n" : "\n");
    if ((again && !join_busy()) || state == OFF || state == BROKEN) radio_look(1);
    join_report(text + n);
    n += (int)strlen(text + n);
    for (int i = 0; i < net_count; i++) {
        int v = nets[i].signal < 0 ? -nets[i].signal : 0, c = nets[i].channel;
        char line[16] = {'-', (char)('0' + v / 100 % 10), (char)('0' + v / 10 % 10), (char)('0' + v % 10), ' ', 'c', 'h', ' ',
                         c > 9 ? '1' : ' ', (char)('0' + c % 10), ' ', ' ', 0};
        ADD(line);
        ADD(nets[i].kind == NET_OPEN ? "open    " : nets[i].kind == NET_LOCKED ? "locked  " : "other   ");
        for (const uint8_t *q = nets[i].name; *q; q++) if (n < (int)sizeof text - 2) text[n++] = *q >= 32 && *q < 127 ? (char)*q : '?';
        ADD(nets[i].name[0] ? "\n" : "(hidden)\n");
    }
    text[n] = 0;
    return text;
}
