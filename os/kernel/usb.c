// The USB cable to the PC. The frame shows up as an adb device named "picoframe", so the PC
// needs no new driver or program. Only what we use of adb is here:
//   adb shell log | shot | touch X Y | linux | again      see command()
//   adb exec-in run < FILE                                a new kernel, started from memory: mkkernel.py try
//   adb reboot [recovery]                                 our kernel again, or Linux in the recovery slot
//   adb push FILE .../bridge.key, adb reverse             what bridge/bridge.py does
// The controller is a Synopsys DWC2, fed by hand without its DMA. Nothing here ever waits.
#include "hw.h"
#include "../core/hub.h"
#include "../core/app.h"
#include "../core/gfx.h"
#include "../core/plat.h"

enum { USB = 0x10180000, GAHBCFG = USB + 8, GUSBCFG = USB + 0xc, GRSTCTL = USB + 0x10, GINTSTS = USB + 0x14,
       GRXSTSP = USB + 0x20, GRXFSIZ = USB + 0x24, GNPTXFSIZ = USB + 0x28, GHWCFG1 = USB + 0x44, DIEPTXF1 = USB + 0x104,
       DCFG = USB + 0x800, DCTL = USB + 0x804, DSTS = USB + 0x808, PCGCCTL = USB + 0xe00 };
#define IN(ep, r) (USB + 0x900 + (ep) * 0x20 + (r)) // r: 0 control, 8 events, 0x10 size, 0x18 room
#define OUT(ep, r) (USB + 0xb00 + (ep) * 0x20 + (r))
#define FIFO(ep) (USB + 0x1000 + (ep) * 0x1000)
#define ENABLE (1u << 31)
enum { DISABLE = 1 << 30, DATA0 = 1 << 28, SNAK = 1 << 27, CNAK = 1 << 26, STALL = 1 << 21, BULK = 2 << 18, ACTIVE = 1 << 15 };

int memcmp(const void *, const void *, size_t);
void *memmove(void *, const void *, size_t);

static int ep_in, ep_out, packet = 512, configured, quiet;

// ---- adb: messages and streams -------------------------------------------

#define A(a, b, c, d) ((uint32_t)a | b << 8 | c << 16 | (uint32_t)d << 24)
enum { CNXN = A('C', 'N', 'X', 'N'), OPEN = A('O', 'P', 'E', 'N'), OKAY = A('O', 'K', 'A', 'Y'), WRTE = A('W', 'R', 'T', 'E'),
       CLSE = A('C', 'L', 'S', 'E') };
enum { BODY = 4096 };
typedef struct { uint32_t cmd, a, b, len, sum, magic; } Msg;

enum { FREE, REPLY, SYNC, LINK, LOAD };
typedef struct {
    int kind, busy, closing; // busy: something was sent and not yet acknowledged
    uint32_t remote, id;
    const uint8_t *from;     // what is still to be sent
    uint32_t left;
    uint8_t small[2048];
} Stream;
static Stream streams[6];
static uint32_t ids;

static struct { uint32_t cmd, a, b; } quick[32]; // messages without a body
static uint32_t quick_in, quick_out;

static Msg send_msg;
static uint32_t send_body[BODY / 4];
static int sending; // 0 nothing, 1 the header, 2 the body

static void quickly(uint32_t cmd, uint32_t a, uint32_t b) {
    if (quick_in - quick_out < 32) quick[quick_in].cmd = cmd, quick[quick_in].a = a, quick[quick_in].b = b, quick_in++;
    // The index wraps by itself only at 2^32, so keep it small.
    if (quick_in == 32 && quick_out) {
        memmove(quick, quick + quick_out, (32 - quick_out) * sizeof *quick);
        quick_in -= quick_out, quick_out = 0;
    }
}

static void say(Stream *s, const void *p, uint32_t n) { // add to a stream's small buffer
    if (!s->left) s->from = s->small;
    else if (s->from != s->small) {
        if (s->from < s->small || s->from >= s->small + sizeof s->small) return;
        memmove(s->small, s->from, s->left);
        s->from = s->small;
    }
    if (s->left + n > sizeof s->small) return;
    memcpy(s->small + s->left, p, n);
    s->left += n;
}
static void say_text(Stream *s, const char *t) { say(s, t, strlen(t)); }

static Stream *stream_new(int kind, uint32_t remote) {
    for (int i = 0; i < 6; i++) {
        Stream *s = &streams[i];
        if (s->kind) continue;
        s->kind = kind, s->remote = remote, s->left = 0, s->busy = s->closing = 0;
        s->id = ++ids;
        return s;
    }
    return 0;
}

// ---- the bridge: weather, time and the coding agent ----------------------

static char key[80], line[4096];
static int key_len, reversed, linked, line_len;
static uint64_t link_at;

static Stream *link_stream(void) {
    for (int i = 0; i < 6; i++) if (streams[i].kind == LINK) return &streams[i];
    return 0;
}

int plat_link(void) { return linked && !quiet; }

int plat_send(const char *text) {
    Stream *s = link_stream();
    uint32_t n = strlen(text);
    if (!linked || !s || s->left + n + 1 > sizeof s->small) return 0;
    say(s, text, n);
    say(s, "\n", 1);
    return 1;
}

static void link_data(const char *p, uint32_t n) {
    for (; n; n--, p++) {
        if (*p != '\n') {
            if (line_len < (int)sizeof line - 1) line[line_len++] = *p;
            continue;
        }
        line[line_len] = 0;
        line_len = 0;
        if (line[0] == 'O' && line[1] == 'K' && !line[2]) linked = 1, klog("usb: bridge connected"), plat_send("HIST"); // the chat so far
        else if (linked) link_line(line);
    }
}

static void link_poll(void) {
    if (!reversed || !key_len || link_stream() || now_us() < link_at) return;
    Stream *s = stream_new(LINK, 0);
    if (s) s->busy = 1, line_len = 0; // its OPEN goes out from send_next
}

static void stream_end(Stream *s) {
    if (s->kind == LINK) {
        if (linked) klog("usb: bridge disconnected");
        linked = 0;
        // Do not call again until the bridge asks, which it does every 4 seconds. With no
        // bridge, each call would hold up everything adb does on the PC for 2 seconds.
        reversed = 0;
    }
    s->kind = FREE;
}

// ---- what the PC can ask for ---------------------------------------------

static const char *after(const char *s, const char *start) { // what follows start, or 0
    while (*start) if (*s++ != *start++) return 0;
    return s;
}

static int number(const char **s) {
    int v = 0;
    while (**s == ' ') ++*s;
    while (**s >= '0' && **s <= '9') v = v * 10 + *(*s)++ - '0';
    return v;
}

// A new kernel: its own size is at 0x2c, and a checksum of it all comes after it.
static uint32_t loaded;

static void load_data(const uint8_t *p, uint32_t n) {
    uint8_t *to = (uint8_t *)LOAD_AT;
    if (loaded + n > LOAD_MAX) return;
    memcpy(to + loaded, p, n);
    loaded += n;
    const uint32_t *h = (const uint32_t *)LOAD_AT;
    if (loaded < 0x40 || loaded != h[11] + 4) return;
    const char *why = plat_run(h, (int)loaded);
    if (why) klog("usb: %s", why);
}

static void command(Stream *s, const char *c) {
    const char *t;
    if (after(c, "run")) {
        s->kind = LOAD, loaded = 0;
        return;
    }
    s->closing = 1;
    if (after(c, "log")) s->from = (const uint8_t *)LOG_AT, s->left = (uint32_t)log_length();
    else if (after(c, "shot")) s->from = (const uint8_t *)gfx_px, s->left = W * H * 4; // turned, as the panel is
    else if ((t = after(c, "touch "))) {
        int x = number(&t), y = number(&t);
        tap(x, y);
        say_text(s, "ok\n");
    } else if (after(c, "linux")) say_text(s, "starting Linux\n"), leave_soon(TO_LINUX);
    else if (after(c, "again")) say_text(s, "starting our kernel again\n"), leave_soon(TO_OURS);
    else if ((t = after(c, "github "))) hub_key(t), say_text(s, "kept\n");
    else if ((t = after(c, "repo "))) hub_repo(t), say_text(s, "kept\n");
    else if ((t = after(c, "place"))) say_text(s, weather_place(t) ? "kept\n" : "no place of its own now. Say: place 47.6 -122.3 Name\n");
    else if ((t = after(c, "get "))) fetch(t), say_text(s, "see the log\n");
    else if (after(c, "wifi")) {
        const char *text = wifi_report(!!after(c, "wifi scan"));
        s->from = (const uint8_t *)text, s->left = strlen(text);
    }
    else if (!after(c, "chmod")) say_text(s, "This is picoframe. It knows: log, shot, touch X Y, linux, again, wifi, wifi scan, get URL, github KEY, repo OWNER/NAME, place LAT LON NAME\n");
}

static void opened(const char *what, uint32_t remote) {
    const char *t;
    Stream *s = stream_new(REPLY, remote);
    if (!s) return quickly(CLSE, 0, remote);
    if ((t = after(what, "shell:")) || (t = after(what, "exec:"))) command(s, t);
    else if (after(what, "sync:")) s->kind = SYNC;
    else if ((t = after(what, "reboot:"))) s->closing = 1, leave_soon(after(t, "recovery") ? TO_LINUX : TO_OURS);
    else if ((t = after(what, "reverse:"))) {
        s->closing = 1;
        if (after(t, "forward:tcp:7777;tcp:7777")) reversed = 1, link_at = now_us() + 100000; // once the PC has noted it
        say_text(s, "OKAY");
    } else {
        s->kind = FREE;
        return quickly(CLSE, 0, remote);
    }
    quickly(OKAY, s->id, remote);
}

// adb push. Takes only the bridge's key; everything else is refused.
static struct { uint8_t head[8]; uint32_t have, left, what; int is_key; char name[128]; uint32_t name_len; } sync;

static void sync_data(Stream *s, const uint8_t *p, uint32_t n) {
    enum { STAT = A('S', 'T', 'A', 'T'), SEND = A('S', 'E', 'N', 'D'), DATA = A('D', 'A', 'T', 'A'), DONE = A('D', 'O', 'N', 'E'),
           QUIT = A('Q', 'U', 'I', 'T'), FAIL = A('F', 'A', 'I', 'L') };
    while (n) {
        if (sync.have < 8) {
            sync.head[sync.have++] = *p++, n--;
            if (sync.have < 8) continue;
            memcpy(&sync.what, sync.head, 4), memcpy(&sync.left, sync.head + 4, 4);
            sync.name_len = 0;
            if (sync.what == DONE) {
                static const uint32_t good[2] = {OKAY, 0}, bad[2] = {FAIL, 9};
                if (sync.is_key) say(s, good, 8), klog("usb: got the bridge's key");
                else say(s, bad, 8), say(s, "not taken", 9);
                sync.have = 0;
            } else if (sync.what == QUIT) {
                s->closing = 1;
                return;
            } else if (sync.what != STAT && sync.what != SEND && sync.what != DATA) {
                klog("usb: push asked %x", sync.what);
                s->closing = 1;
                return;
            }
        }
        while (n && sync.left) {
            char c = (char)*p++;
            n--, sync.left--;
            if (sync.what == DATA) {
                if (sync.is_key && c > ' ' && key_len < (int)sizeof key - 1) key[key_len++] = c;
            } else if (sync.name_len < sizeof sync.name - 1) sync.name[sync.name_len++] = c;
        }
        if (sync.have == 8 && !sync.left) {
            sync.have = 0;
            if (sync.what == STAT) {
                static const uint32_t none[4] = {STAT, 0, 0, 0};
                say(s, none, 16);
            } else if (sync.what == SEND) {
                sync.name[sync.name_len] = 0;
                sync.is_key = 0;
                for (const char *t = sync.name; *t; t++) if (after(t, "bridge.key")) sync.is_key = 1;
                if (sync.is_key) key_len = 0;
            }
        }
    }
}

static void received(const Msg *m, uint8_t *body) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < m->len; i++) sum += body[i];
    if (m->cmd == WRTE && sum != m->sum) klog("usb: checksum %x, not %x", sum, m->sum);
    body[m->len] = 0;
    if (m->cmd == CNXN) { // a new conversation
        for (int i = 0; i < 6; i++) if (streams[i].kind) stream_end(&streams[i]);
        quick_in = quick_out = 0;
        reversed = 0;
        quickly(CNXN, 0, 0);
        klog("usb: adb connected");
        return;
    }
    if (m->cmd == OPEN) return opened((const char *)body, m->a);
    Stream *s = 0;
    for (int i = 0; i < 6; i++) if (streams[i].kind && streams[i].id == m->b) s = &streams[i];
    if (!s) {
        if (m->cmd == WRTE) quickly(CLSE, 0, m->a);
        return;
    }
    if (m->cmd == OKAY) {
        if (s->kind == LINK && !s->remote) {
            s->remote = m->a;
            say_text(s, "KEY ");
            say(s, key, (uint32_t)key_len);
            say_text(s, "\n");
        }
        s->busy = 0;
    } else if (m->cmd == CLSE) stream_end(s);
    else if (m->cmd == WRTE) {
        quickly(OKAY, s->id, s->remote);
        if (s->kind == SYNC) sync_data(s, body, m->len);
        if (s->kind == LINK) link_data((const char *)body, m->len);
        if (s->kind == LOAD) load_data(body, m->len);
    }
}

// Picks the next message to send. 1 if there is one, in send_msg and send_body.
static int send_next(void) {
    static const char banner[] = "device::ro.product.name=picoframe;ro.product.model=picoframe;ro.product.device=picoframe;";
    Msg *m = &send_msg;
    m->len = 0;
    if (quick_out < quick_in) {
        m->cmd = quick[quick_out].cmd, m->a = quick[quick_out].a, m->b = quick[quick_out].b;
        if (++quick_out == quick_in) quick_in = quick_out = 0;
        if (m->cmd == CNXN) m->a = 0x01000000, m->b = BODY, m->len = sizeof banner - 1, memcpy(send_body, banner, m->len);
    } else {
        static int turn;
        Stream *s = 0;
        for (int i = 0; i < 6 && !s; i++) {
            Stream *c = &streams[turn = (turn + 1) % 6];
            if (c->kind == LINK && !c->remote && c->busy == 1) s = c;
            else if (c->kind && !c->busy && (c->left || c->closing)) s = c;
        }
        if (!s) return 0;
        m->a = s->id, m->b = s->remote;
        if (s->busy) m->cmd = OPEN, m->len = 9, memcpy(send_body, "tcp:7777", 9), s->busy = 2;
        else if (s->left) {
            m->cmd = WRTE, m->len = s->left < BODY ? s->left : BODY;
            memcpy(send_body, s->from, m->len);
            s->from += m->len, s->left -= m->len, s->busy = 1;
        } else m->cmd = CLSE, stream_end(s);
    }
    const uint8_t *p = (const uint8_t *)send_body;
    m->sum = 0;
    for (uint32_t i = 0; i < m->len; i++) m->sum += p[i];
    m->magic = ~m->cmd;
    return 1;
}

// Takes what arrives as one long row of bytes: a header, its body, a header...
static void take(const uint8_t *p, uint32_t n) {
    static Msg m;
    static uint32_t have;
    static uint8_t body[BODY + 4];
    if (!p) {
        have = 0;
        return;
    }
    while (n) {
        uint32_t want = have < sizeof m ? sizeof m - have : sizeof m + m.len - have, k = n < want ? n : want;
        memcpy(have < sizeof m ? (uint8_t *)&m + have : body + have - sizeof m, p, k);
        have += k, p += k, n -= k;
        if (have < sizeof m) return;
        if (have == sizeof m && (m.magic != ~m.cmd || m.len > BODY)) {
            klog("usb: not a message: %x %x", m.cmd, m.len);
            have = 0;
            return;
        }
        if (have == sizeof m + m.len) have = 0, received(&m, body);
    }
}

// ---- the controller ------------------------------------------------------

static struct { const uint8_t *p; uint32_t left, now; } tx[2]; // endpoint 0 and the bulk one: still to be put in, and being sent
static uint8_t control[256];
static uint32_t setup[2];
static int zero_after;

static void tx_start(int i, const void *p, uint32_t n) {
    int ep = i ? ep_in : 0;
    uint32_t size = i ? (uint32_t)packet : 64, packets = n ? (n + size - 1) / size : 1;
    tx[i].p = p, tx[i].left = n;
    wr(IN(ep, 0x10), packets << 19 | n);
    wr(IN(ep, 0), rd(IN(ep, 0)) | ENABLE | CNAK);
}

static void tx_fill(int i) {
    int ep = i ? ep_in : 0;
    uint32_t size = i ? (uint32_t)packet : 64;
    while (tx[i].left) {
        uint32_t n = tx[i].left < size ? tx[i].left : size;
        if ((rd(IN(ep, 0x18)) & 0xffff) < (n + 3) / 4) return;
        for (uint32_t k = 0; k < n; k += 4) {
            uint32_t w = 0;
            memcpy(&w, tx[i].p + k, n - k < 4 ? n - k : 4);
            wr(FIFO(ep), w);
        }
        tx[i].p += n, tx[i].left -= n;
    }
}

static void arm_control(void) {
    wr(OUT(0, 0x10), 3u << 29 | 1 << 19 | 64);
    wr(OUT(0, 0), rd(OUT(0, 0)) | ENABLE | CNAK);
}

static void arm_bulk(void) {
    wr(OUT(ep_out, 0x10), (uint32_t)(BODY / packet) << 19 | BODY);
    wr(OUT(ep_out, 0), rd(OUT(ep_out, 0)) | ENABLE | CNAK);
}

static uint32_t flushing_since;
static void flush(int what) { // 0 to 15 one sending buffer, 16 all of them, -1 the receiving one
    wr(GRSTCTL, what < 0 ? 1 << 4 : 1 << 5 | (uint32_t)what << 6);
    flushing_since = (uint32_t)now_us();
    while (rd(GRSTCTL) & 0x30 && (uint32_t)now_us() - flushing_since < 1000) {}
}

static void quiet_all(void) { // forget everything that was under way
    if (configured && rd(IN(ep_in, 0)) & ENABLE) wr(IN(ep_in, 0), rd(IN(ep_in, 0)) | DISABLE | SNAK);
    flush(16);
    tx[0].left = tx[1].left = 0;
    sending = configured = 0;
    take(0, 0);
    for (int i = 0; i < 6; i++) if (streams[i].kind) stream_end(&streams[i]);
    quick_in = quick_out = 0;
    reversed = 0;
}

static void configure(void) {
    quiet_all();
    wr(DIEPTXF1, 256u << 16 | 288);
    wr(IN(ep_in, 0), ACTIVE | BULK | DATA0 | SNAK | 1 << 22 | (uint32_t)packet);
    wr(OUT(ep_out, 0), ACTIVE | BULK | DATA0 | SNAK | (uint32_t)packet);
    arm_bulk();
    configured = 1;
}

static uint32_t describe(uint32_t what) { // fills control, returns the length or 0
    static const char *const text[] = {0, "picoframe", "picoframe", "picoframe"};
    uint32_t kind = what >> 8, i = what & 255;
    if (kind == 1) {
        static const uint8_t d[18] = {18, 1, 0, 2, 0, 0, 0, 64, 0x07, 0x22, 0x06, 0x00, 0x00, 0x01, 1, 2, 3, 1};
        memcpy(control, d, 18);
        return 18;
    }
    if (kind == 6) {
        static const uint8_t d[10] = {10, 6, 0, 2, 0, 0, 0, 64, 1, 0};
        memcpy(control, d, 10);
        return 10;
    }
    if (kind == 2 || kind == 7) {
        int size = (kind == 2) == (packet == 512) ? 512 : 64;
        uint8_t d[32] = {9, (uint8_t)kind, 32, 0, 1, 1, 0, 0x80, 250, 9, 4, 0, 0, 2, 0xff, 0x42, 1, 0,
                         7, 5, (uint8_t)(0x80 | ep_in), 2, (uint8_t)size, (uint8_t)(size >> 8), 0,
                         7, 5, (uint8_t)ep_out, 2, (uint8_t)size, (uint8_t)(size >> 8), 0};
        memcpy(control, d, 32);
        return 32;
    }
    if (kind == 3 && i < 4) {
        uint32_t n = 2;
        if (!i) control[n++] = 9, control[n++] = 4;
        else for (const char *s = text[i]; *s; s++) control[n++] = (uint8_t)*s, control[n++] = 0;
        control[0] = (uint8_t)n, control[1] = 3;
        return n;
    }
    return 0;
}

static void on_setup(void) {
    uint32_t type = setup[0] & 255, req = setup[0] >> 8 & 255, value = setup[0] >> 16, index = setup[1] & 0xffff, max = setup[1] >> 16;
    int n = -1; // how much to answer; -1 refuses
    if (type == 0x80 && req == 6) {
        n = (int)describe(value);
        if (!n) n = -1;
    } else if (type == 0 && req == 5) wr(DCFG, (rd(DCFG) & ~0x7f0u) | (value & 127) << 4), n = 0;
    else if (type == 0 && req == 9) {
        if (value) configure();
        else quiet_all();
        klog("usb: %s", value ? "in use by the PC" : "let go by the PC");
        n = 0;
    } else if (type == 0x80 && req == 8) control[0] = (uint8_t)configured, n = 1;
    else if (type >> 7 && !(type & 0x60) && req == 0) control[0] = control[1] = 0, n = 2;
    else if (type == 0x81 && req == 10) control[0] = 0, n = 1;
    else if (type == 1 && req == 11) n = 0;
    else if (type == 2 && req == 1 && configured) { // the PC starts counting packets afresh
        uint32_t r = (int)(index & 15) == ep_in && index >> 7 ? IN(ep_in, 0) : OUT(ep_out, 0);
        wr(r, (rd(r) & ~(uint32_t)STALL) | DATA0);
        n = 0;
    }
    arm_control();
    if (n < 0) {
        wr(IN(0, 0), rd(IN(0, 0)) | STALL);
        wr(OUT(0, 0), rd(OUT(0, 0)) | STALL);
        return;
    }
    zero_after = n && (uint32_t)n < max && !(n & 63);
    if ((uint32_t)n > max) n = (int)max;
    tx_start(0, control, (uint32_t)n); // everything we say fits in one packet of 64
    tx_fill(0);
}

static int start_step;
static uint64_t start_at;

// Same steps and waits as the maker's Linux (usb20otg_soft_reset and what comes before it).
static void start(void) {
    if (now_us() < start_at) return;
    uint32_t wait = 0;
    switch (start_step++) {
    case 0:
        wr(GRF + 0x17c, 0x00010000);     // the part that drives the cable awake
        wr(GRF + 0x298, 0x00040000);
        wr(GRF + 0x29c, 0x78000000);
        wr(GRF + 0x17c, 0x00030001);
        wr(CRU + 0x128, 1 << 23 | 1 << 7); // and into reset
        wait = 15;
        break;
    case 1: wr(GRF + 0x17c, 0x00030002), wait = 1500; break;
    case 2: wr(CRU + 0x128, 1 << 23), wait = 2; break;
    case 3: wr(CRU + 0x120, 0x00a000a0), wait = 2; break; // the controller itself
    case 4: wr(CRU + 0x120, 0x00a00000), wait = 100; break;
    case 5: {
        uint32_t id = rd(USB + 0x40), c1 = rd(GHWCFG1), c2 = rd(GHWCFG1 + 4), c3 = rd(GHWCFG1 + 8), c4 = rd(GHWCFG1 + 12);
        klog("usb: controller %x, made with %x %x %x %x", id, c1, c2, c3, c4);
        for (int i = 15; i; i--) {
            uint32_t way = c1 >> i * 2 & 3;
            if (i > (int)(c2 >> 10 & 15)) continue;
            if (way == 0 || way == 1) ep_in = i;
        }
        for (int i = 15; i; i--) if (i <= (int)(c2 >> 10 & 15) && i != ep_in && !(c1 >> i * 2 & 1)) ep_out = i;
        if (id >> 16 != 0x4f54 || !ep_in || !ep_out || !(c4 >> 25 & 1) || c3 >> 16 < 544) {
            klog("usb: not as expected, left off");
            start_step = 99;
            return;
        }
        wr(PCGCCTL, 0);
        wr(DCTL, 2); // not there yet, for the PC
        wr(GRSTCTL, 1);
        break;
    }
    case 6:
        if (rd(GRSTCTL) & 1 || !(rd(GRSTCTL) >> 31)) {
            if (now_us() - start_at < 20000) start_step--;
            else klog("usb: reset did not finish"), start_step = 99;
            return;
        }
        { // always a device, never a host
            int wide = !!(rd(GHWCFG1 + 12) >> 14 & 3);
            wr(GUSBCFG, (rd(GUSBCFG) & ~(1u << 29 | 15 << 10 | 1 << 3 | 1 << 4 | 1 << 6 | 7)) | 1 << 30 | (wide ? 5 : 9) << 10 | (uint32_t)wide << 3 | 7);
        }
        wait = 50000;
        break;
    case 7:
        wr(GAHBCFG, 0);
        wr(DCFG, 1 << 2); // high speed
        wr(GRXFSIZ, 256);
        wr(GNPTXFSIZ, 32 << 16 | 256);
        wr(DIEPTXF1, 256u << 16 | 288);
        flush(16);
        flush(-1);
        wr(GINTSTS, ~0u);
        wr(DCTL, 0); // here we are
        klog("usb: waiting for the PC, sending on %d, receiving on %d", ep_in, ep_out);
        break;
    }
    start_at = now_us() + wait;
}

void usb_poll(void) {
    if (start_step == 99) return;
    if (start_step < 8) return start();
    uint32_t now = rd(GINTSTS);
    if (now & 1 << 11) wr(GINTSTS, 1 << 11), quiet = 1; // no life on the cable: unplugged, or the PC sleeps
    if (now & 1u << 31) wr(GINTSTS, 1u << 31), quiet = 0;
    if (now & 1 << 12) { // the PC resets us
        wr(GINTSTS, 1 << 12);
        quiet_all();
        quiet = 0;
        wr(DCFG, rd(DCFG) & ~0x7f0u);
        wr(OUT(0, 0), rd(OUT(0, 0)) | SNAK);
        arm_control();
    }
    if (now & 1 << 13) {
        wr(GINTSTS, 1 << 13);
        packet = rd(DSTS) >> 1 & 3 ? 64 : 512;
        wr(DCTL, rd(DCTL) | 1 << 8);
        klog("usb: plugged in, %s speed", packet == 512 ? "high" : "full");
    }
    for (int i = 0; i < 16 && rd(GINTSTS) & 1 << 4; i++) {
        uint32_t s = rd(GRXSTSP), ep = s & 15, n = s >> 4 & 0x7ff, what = s >> 17 & 15;
        static uint32_t data[256];
        for (uint32_t k = 0; k < (n + 3) / 4; k++) {
            uint32_t w = rd(FIFO(0));
            if (k < 256) data[k] = w;
        }
        if (what == 6) setup[0] = data[0], setup[1] = data[1];
        else if (what == 2 && (int)ep == ep_out) take((uint8_t *)data, n), quiet = 0;
        else if (what == 3 && (int)ep == ep_out && configured) arm_bulk();
        else if (what == 3 && !ep) arm_control();
    }
    uint32_t e = rd(OUT(0, 8));
    if (e) wr(OUT(0, 8), e);
    if (e & 8) on_setup();
    if (configured && (e = rd(OUT(ep_out, 8)))) wr(OUT(ep_out, 8), e);
    e = rd(IN(0, 8));
    if (e) wr(IN(0, 8), e);
    if (e & 1 && zero_after) zero_after = 0, tx_start(0, control, 0);
    if (!configured) return;

    link_poll();
    for (int i = 0; i < 8; i++) {
        e = rd(IN(ep_in, 8));
        if (e & 1 && sending) { // the header or the body has gone
            wr(IN(ep_in, 8), 1);
            if (sending == 1 && send_msg.len) sending = 2, tx_start(1, send_body, send_msg.len);
            else sending = 0;
        }
        if (!sending) {
            if (!send_next()) return;
            sending = 1;
            tx_start(1, &send_msg, sizeof send_msg);
        }
        tx_fill(1);
    }
}

void usb_end(void) { // before a restart, so that the PC notices
    if (start_step >= 8 && start_step < 99) wr(DCTL, 2);
}
