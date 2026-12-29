// Our own kernel: no Linux. Turns on memory management and caches, takes over the screen
// U-Boot left on, starts the touch chip and runs the apps. What happened is kept in memory,
// where the maker's Linux may show it as /proc/last_kmsg after a restart. See docs/KERNEL.md.
#include <stdarg.h>
#include "hw.h"
#include "wifi.h"
#include "net.h"
#include "../core/http.h"
#include "../core/app.h"
#include "../core/gfx.h"
#include "../core/plat.h"

#define CP_R(v, op1, n, m, op2) __asm__ volatile("mrc p15, " #op1 ", %0, " #n ", " #m ", " #op2 : "=r"(v))
#define CP_W(v, op1, n, m, op2) __asm__ volatile("mcr p15, " #op1 ", %0, " #n ", " #m ", " #op2 ::"r"(v))
extern char _start[], _end[];
extern uint32_t pixels[W * H]; // from kernel.ld, outside what is cleared at the start
extern const uint32_t build_time; // local time, set by the packer
static uint32_t *const live = (uint32_t *)SCREEN; // the one picture the panel shows
static int screen_on;
static uint32_t description; // of the hardware, from U-Boot; we only note where it is

// ---- time ----------------------------------------------------------------

static uint32_t ticks_per_us = 24;
static uint64_t boot_ticks;

static uint64_t ticks(void) {
    uint32_t lo, hi;
    isb();
    __asm__ volatile("mrrc p15, 1, %0, %1, c14" : "=r"(lo), "=r"(hi)); // virtual counter
    return (uint64_t)hi << 32 | lo;
}

uint64_t now_us(void) { return (ticks() - boot_ticks) / ticks_per_us; }
void wait_us(uint32_t us) { for (uint64_t t = now_us() + us; now_us() < t;) {} }

// ---- log -----------------------------------------------------------------

static uint32_t log_at;

int log_length(void) { return (int)log_at; }

static void put_char(char c) {
    if (log_at < LOG_SIZE) *(volatile char *)(uintptr_t)(LOG_AT + log_at++) = c;
}

static void put_unsigned(uint32_t v, unsigned base, int width) {
    char t[12];
    int n = 0;
    do t[n++] = "0123456789abcdef"[v % base]; while (v /= base);
    while (n < width) t[n++] = base == 16 ? '0' : ' ';
    while (n) put_char(t[--n]);
}

void klog(const char *f, ...) {
    va_list a;
    va_start(a, f);
    uint32_t ms = boot_ticks ? (uint32_t)(now_us() / 1000) : 0;
    put_char('['), put_unsigned(ms / 1000, 10, 4), put_char('.');
    put_char('0' + ms / 100 % 10), put_char('0' + ms / 10 % 10), put_char('0' + ms % 10), put_char(']'), put_char(' ');
    for (; *f; f++) {
        if (*f != '%') {
            put_char(*f);
            continue;
        }
        f++;
        if (*f == 's') for (const char *s = va_arg(a, const char *); *s; s++) put_char(*s);
        else if (*f == 'x') put_unsigned(va_arg(a, uint32_t), 16, 8);
        else if (*f == 'u') put_unsigned(va_arg(a, uint32_t), 10, 0);
        else if (*f == 'c') put_char((char)va_arg(a, int));
        else if (*f == 'd') {
            int v = va_arg(a, int);
            if (v < 0) put_char('-');
            put_unsigned(v < 0 ? -(uint32_t)v : (uint32_t)v, 10, 0);
        }
    }
    put_char('\n');
    va_end(a);
    dsb(); // it must be in memory before whatever comes next
}

// ---- faults --------------------------------------------------------------

// How we were started. When the system in the startup slot fails, Linux is next. When another
// one does, the one in the slot is.
static int started_as, opened_app = -1, flipped;

static void show_fault(const char *what, uint32_t pc, uint32_t addr) {
    if (!screen_on) return;
    char line[24], *p = line;
    gfx_clip(0, 0, W, H);
    gfx_fill(0, 0, W, H, 0x5a1020, 255);
    gfx_text(F_DATE, 80, 200, LEFT, "Our kernel hit a problem", 0xffffff, 255);
    gfx_text(F_UI, 80, 290, LEFT, what, 0xffffff, 255);
    for (int k = 0; k < 2; k++) {
        for (int i = 28; i >= 0; i -= 4) *p++ = "0123456789abcdef"[(k ? addr : pc) >> i & 15];
        *p++ = ' ';
    }
    *p = 0;
    gfx_text(F_MONO, 80, 350, LEFT, line, 0xffffff, 255);
    gfx_text(F_UI, 80, 430, LEFT, started_as == RUN_SLOT ? "Starting Linux" : "Starting again", 0xffffff, 200);
    gfx_copy(live, flipped);
    dsb();
    wait_us(12000000);
}

void kfault(int kind, uint32_t *r, uint32_t spsr) {
    static int again;
    static const char *const names[8] = {"reset", "undefined instruction", "supervisor call", "bad jump",
                                         "bad memory access", "unused", "interrupt", "fast interrupt"};
    if (again++) restart(started_as != RUN_SLOT);
    uint32_t dfsr, dfar, ifsr, ifar;
    CP_R(dfsr, 0, c5, c0, 0);
    CP_R(ifsr, 0, c5, c0, 1);
    CP_R(dfar, 0, c6, c0, 0);
    CP_R(ifar, 0, c6, c0, 2);
    klog("FAULT %s at pc %x, cpsr %x", names[kind & 7], r[13], spsr);
    klog("data %x status %x, instruction %x status %x", dfar, dfsr, ifar, ifsr);
    for (int i = 0; i < 13; i += 4) klog("r%d: %x %x %x %x", i, r[i], r[i + 1], r[i + 2], i < 12 ? r[i + 3] : 0);
    show_fault(names[kind & 7], r[13], kind == 4 ? dfar : ifar);
    store_end();
    restart(started_as != RUN_SLOT);
}

// ---- memory --------------------------------------------------------------

static uint32_t table[4096] __attribute__((aligned(16384)));

static void map(uint32_t base, int mb, uint32_t bits) {
    for (int i = 0; i < mb; i++) table[(base >> 20) + i] = (base + ((uint32_t)i << 20)) | bits;
}

static void memory_on(void) {
    enum { SECTION = 2, NO_RUN = 1 << 4, ACCESS = 3 << 10, B = 4, C = 8, TEX1 = 1 << 12, SHARED = 1 << 16 };
    map(DEV_BASE, DEV_MB, SECTION | NO_RUN | ACCESS | B);
    map(RAM_BASE, RAM_MB, SECTION | NO_RUN | ACCESS | TEX1 | C | B | SHARED);
    map(LINK_AT, 16, SECTION | ACCESS | TEX1 | C | B | SHARED);
    // The screen and the log skip the cache, so the display and a restart see them.
    map(SCREEN, SCREEN_MB, SECTION | NO_RUN | ACCESS | TEX1);
    map(LOG_AT & 0xfff00000, 1, SECTION | NO_RUN | ACCESS | TEX1);
    dsb();
    uint32_t v;
    CP_R(v, 0, c1, c0, 1);
    if (!(v & 0x40)) { // the caches of a Cortex-A7 only work with this bit
        v |= 0x40;
        CP_W(v, 0, c1, c0, 1);
        isb();
    }
    CP_W(0, 0, c2, c0, 2);
    CP_W((uint32_t)table | 0x4a, 0, c2, c0, 0); // table walks use the cache
    CP_W(1, 0, c3, c0, 0);
    CP_W(0, 0, c8, c7, 0);
    CP_W(0, 0, c7, c5, 0);
    CP_W(0, 0, c7, c5, 6);
    dsb();
    isb();
    CP_R(v, 0, c1, c0, 0);
    v &= ~(1u << 28 | 1u << 29 | 1u << 25 | 1u << 13 | 2);
    v |= 1 | 4 | 1 << 11 | 1 << 12;
    CP_W(v, 0, c1, c0, 0);
    isb();
}

// ---- what the apps ask for -----------------------------------------------

static uint32_t idle_us, stat_idle;
static uint64_t stat_at;
static int mhz;

void plat_log(const char *s) { klog("%s", s); }

// No clock chip: starts from the local time at which this image was packed, or the last
// time in storage if that is later. It loses the time spent switched off.
static uint32_t started_at, time_kept;
static uint32_t utc_at_start; // 0 until someone told us
static int zone, zone_known;  // our clock is this many seconds ahead of Greenwich

static uint32_t seconds(void) {
    if (!started_at) started_at = *(volatile const uint32_t *)&build_time;
    return started_at + (uint32_t)(now_us() / 1000000);
}

static int smooth;

int plat_smooth(int on) {
    if (on >= 0 && on != smooth) {
        smooth = on;
        klog("smooth picture %s", on ? "on" : "off");
        plat_save("smooth", &smooth, sizeof smooth);
    }
    return 1 + smooth;
}

void store_ready(void) {
    if (plat_load("smooth", &smooth, sizeof smooth)) smooth = smooth == 1;
    store_loaded();
    uint32_t t[2] = {0, 0};
    if (plat_load("time", t, 8)) zone = (int)t[1], zone_known = 1;
    else plat_load("time", t, 4);
    if (t[0] > seconds()) started_at += t[0] - seconds(), app_redraw();
    time_kept = seconds();
}

void store_saving(void) { // the time goes along with every save
    uint32_t t[2] = {time_kept = seconds(), (uint32_t)zone};
    plat_save("time", t, zone_known ? 8 : 4);
}

static int digits(const char **s) {
    int v = 0, minus = **s == '-';
    for (*s += minus; **s >= '0' && **s <= '9'; ++*s) v = v * 10 + **s - '0';
    return minus ? -v : v;
}

static void set_clock(uint32_t t) {
    int off = (int)(t - seconds());
    if (off <= 2 && off >= -2) return;
    klog("clock moved by %d s", off);
    started_at += (uint32_t)off;
    if (time_kept) store_saving();
    app_redraw();
}

void time_is(uint32_t utc) { // from the internet
    utc_at_start = utc - (uint32_t)(now_us() / 1000000);
    klog("the internet tells the time");
    if (zone_known) set_clock(utc + (uint32_t)zone);
}

uint32_t plat_utc(void) { return utc_at_start ? utc_at_start + (uint32_t)(now_us() / 1000000) : 0; }
void plat_random(void *out, int n) { random_bytes(out, (uint32_t)n); }

void plat_zone(int ahead) {
    if (!zone_known || ahead != zone) {
        klog("clock: %d s from Greenwich", ahead);
        zone = ahead, zone_known = 1;
        if (time_kept) store_saving();
    }
    if (utc_at_start) set_clock(plat_utc() + (uint32_t)zone);
}

void link_line(char *s) {
    if (s[0] != 'T' || s[1] != 'M' || s[2] != ' ') return app_line(s);
    const char *p = s + 3;
    uint32_t t = (uint32_t)digits(&p); // the time in Greenwich, and how far from it we are
    if (*p == ' ') p++;
    if (t < 1700000000) return;
    utc_at_start = t - (uint32_t)(now_us() / 1000000);
    int ahead = digits(&p);
    if (!zone_known || ahead != zone) zone = ahead, zone_known = 1, time_kept ? store_saving() : (void)0;
    set_clock(t + (uint32_t)zone);
}

static uint64_t test_us, touched_at;

void store_test(uint32_t s) {
    klog("test run: going back after %u s without a touch", s);
    test_us = s * 1000000ull;
}

static void keep_time(void) {
    if (time_kept && seconds() - time_kept >= 600) store_saving();
}

void plat_clock(Clock *c) {
    uint64_t us = now_us();
    uint32_t t = seconds(), day = t / 86400, s = t % 86400;
    uint32_t z = day + 719468, era = z / 146097, doe = z - era * 146097;
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint32_t mp = (5 * doy + 2) / 153, mon = mp < 10 ? mp + 2 : mp - 10; // from 0
    *c = (Clock){(int)(yoe + era * 400 + (mon < 2)), (int)mon, (int)(doy - (153 * mp + 2) / 5 + 1), (int)((day + 4) % 7),
                 (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60), (int)(us / 1000 % 1000)};
}

void plat_stats(Stats *s) {
    uint64_t t = now_us();
    uint32_t all = (uint32_t)(t - stat_at), idle = idle_us - stat_idle;
    int busy = all && idle < all ? (int)(100 - (uint64_t)idle * 100 / all) : 0;
    stat_at = t, stat_idle = idle_us;
    int self = (int)((_end - _start + SCREEN_MB * 1048576) / 1024);
    *s = (Stats){{busy / 4, busy, -1, -1, -1}, RAM_MB * 1024, self, self, 0, 0, mhz, (int)(t / 1000000), busy * 10};
}

// ---- the main loop -------------------------------------------------------

static int urgent, held_x, held_y;
static uint64_t press_at, hold_since;
static int log_shown, long_hold;
static uint32_t late;

// Touch is as if the frame stands upright; the apps want it as the viewer sees it.
void on_touch(int type, int x, int y, uint64_t t) {
    stir(&x, 4);
    touched_at = t;
    if (flipped) x = W - 1 - x, y = H - 1 - y;
    if (type == DOWN) {
        press_at = hold_since = t;
        held_x = x, held_y = y;
        if (app_secret()) klog("down"); // where would give a password away
        else klog("down %d,%d", x, y);
    }
    if (type == MOVE && (x - held_x) * (x - held_x) + (y - held_y) * (y - held_y) > 40 * 40) hold_since = 0;
    if (type == UP) hold_since = 0;
    urgent = 1;
    if (long_hold) { // this press already did something else
        if (type == UP) long_hold = 0;
        return;
    }
    if (log_shown) {
        if (type == UP) log_shown = 0, app_redraw();
        return;
    }
    app_touch(type, x, y, now_us());
}

// The end of the log, without the long register lists.
static void show_log(const char *foot) {
    const char *p = (const char *)LOG_AT, *end = p + log_at;
    enum { LINES = 24 };
    static char line[LINES][88];
    int n = 0;
    while (p < end) {
        const char *s = p;
        while (p < end && *p != '\n') p++;
        int len = (int)(p++ - s);
        if (len > 19 && s[19] == ':') continue; // "[   0.000] 1010e000: ..."
        int k = len > 87 ? 87 : len;
        memcpy(line[n % LINES], s, k);
        line[n++ % LINES][k] = 0;
    }
    gfx_clip(0, 0, W, H);
    gfx_fill(0, 0, W, H, 0x0c1020, 255);
    for (int i = n > LINES ? n - LINES : 0, y = 34; i < n; i++, y += 30) gfx_text(F_MONO, 14, y, LEFT, line[i % LINES], 0xd0e0ff, 255);
    gfx_text(F_UI, W / 2, H - 20, CENTER, foot, 0xffd98a, 255);
    gfx_copy(live, flipped);
    dsb();
}

#define STAY ((volatile uint32_t *)(LOG_AT + LOG_SIZE)) // tells the next kernel which app was open,
enum { STARTED_AS = 0x4b494e00 };                         // and from the third on how it was started
static int load_kind;
#ifndef FROM_PC // to try storing on the frame: KERNEL_FLAGS=-DFROM_PC=RUN_NEW, then send another
#define FROM_PC RUN_TRIAL
#endif
static uint32_t load_crc;
static uint64_t leave_at, tap_up;
static int leave_to, tap_x, tap_y;

void leave_soon(int where) { leave_at = now_us() + (where == TO_LOADED ? 50000 : 200000), leave_to = where; }
__attribute__((noreturn)) void jump_to(uint32_t at, uint32_t description); // in start.S

static __attribute__((noreturn)) void start_loaded(int how, int place) {
    STAY[2] = STARTED_AS | (uint32_t)how, STAY[3] = (uint32_t)place, STAY[4] = load_crc;
    watchdog_kick();
    jump_to(LOAD_AT, description);
}

void run_kept(int place) {
    ((uint32_t *)LOAD_AT)[13] = seconds() + 1;
    start_loaded(RUN_KEPT, place);
}

void tap(int x, int y) {
    x = x < 0 ? 0 : x >= W ? W - 1 : x, y = y < 0 ? 0 : y >= H ? H - 1 : y;
    tap_x = flipped ? W - 1 - x : x, tap_y = flipped ? H - 1 - y : y;
    on_touch(DOWN, tap_x, tap_y, now_us());
    tap_up = now_us() + 60000;
}

static void leave(const char *why) {
    klog("%s, going back to %s", why, leave_to == TO_LOADED ? "a new kernel" : leave_to ? "our kernel" : "Linux");
    gfx_clip(0, 0, W, H);
    gfx_fill(0, 0, W, H, 0x101a38, 255);
    gfx_text(F_DATE, W / 2, H / 2, CENTER, leave_to ? "Starting again" : "Starting Linux", 0xffffff, 255);
    gfx_copy(live, flipped);
    dsb();
    store_end();
    usb_end();
    wifi_end();
    if (leave_to == TO_LOADED) {
        wait_us(20000); // for the PC to see that we are gone
        STAY[1] = (uint32_t)app_current(), STAY[0] = 0x59415453;
        start_loaded(load_kind, 0);
    }
    wait_us(700000);
    restart(leave_to);
}

// Starts another version of this kernel. One that was built on GitHub lacks the makers' programs for
// the touch and Wi-Fi chips, which are not ours to publish, so it gets a copy of those we run with.
const char *plat_run(const void *system, int n) {
    enum { SIZE = 11, MARK = 12, TIME = 13, BLOBS = 14 };
    const uint32_t *mine = (const uint32_t *)_start;
    uint32_t *h = (uint32_t *)LOAD_AT;
    if (n < 0x100 || n > LOAD_MAX || n & 3) return "What came is not a system.";
    if (system != h) memcpy(h, system, (size_t)n);
    if (h[9] != 0x016f2818 || h[MARK] != mine[MARK] || h[SIZE] != (uint32_t)n - 4) return "What came is not a system.";
    if (crc32(h, h[SIZE]) != h[h[SIZE] / 4]) return "The new system is damaged.";
    for (int i = BLOBS; i < BLOBS + 4; i += 2) {
        uint8_t *to = (uint8_t *)h + h[i];
        if (h[i + 1] != mine[i + 1] || h[i] > h[SIZE] || h[SIZE] - h[i] < h[i + 1]) return "The new system does not fit this frame.";
        uint32_t k = 0;
        while (k < h[i + 1] && !to[k]) k++;
        if (k == h[i + 1]) memcpy(to, _start + mine[i], h[i + 1]);
    }
    h[TIME] = seconds() + 1;
    load_kind = system == h ? FROM_PC : RUN_NEW; // the PC puts it there itself
    load_crc = crc32(h, h[SIZE]);
    klog("a new system, %u bytes", n);
    leave_soon(TO_LOADED);
    return 0;
}

// For trying the network from the PC: adb shell get URL fetches a page and logs what comes.
static int fetching;
static uint64_t fetch_at;

void fetch(const char *url) { fetching = http_get(url), fetch_at = now_us(); }

static void fetch_poll(void) {
    static uint32_t longest;
    uint64_t t = now_us();
    int s = fetching ? http_state(fetching) : HTTP_BUSY;
    uint32_t took = (uint32_t)(now_us() - t);
    if (took > longest) longest = took;
    if (s == HTTP_BUSY) return;
    if (s == HTTP_FAILED) klog("get: %s", http_why);
    klog("get: %u, %u bytes in %u ms, longest step %u us", http_status, http_size, (uint32_t)(now_us() - fetch_at) / 1000, longest);
    char c = http_body[200];
    http_body[200] = 0;
    klog("%s", http_body);
    http_body[200] = c;
    fetching = 0, longest = 0;
}

static void poll(void) {
    static uint64_t failed_at;
    int up, key = button();
    touch_poll();
    store_poll();
    usb_poll();
    wifi_poll();
    net_poll();
    fetch_poll();
    keep_time();
    if (tap_up && now_us() >= tap_up) tap_up = 0, on_touch(UP, tap_x, tap_y, now_us());
    if (leave_at && now_us() >= leave_at) leave("the PC asked");
    if (!hold_since && tilt_read(&up)) { // never turn under a finger
        int f = app_tilt(up, now_us());
        if (f != flipped) klog("screen turned %s", f ? "upside down" : "upright");
        flipped = f;
    }
    int hold = 0;
    if (hold_since && now_us() - hold_since > 4000000) hold = long_hold = 1, hold_since = 0;
    if (test_us && now_us() - touched_at > test_us) leave("test run over");
    if (key == 2 || (hold && log_shown)) leave("asked to stop");
    if (key == 1 || hold) {
        // Let the app see the finger go, somewhere harmless.
        if (hold) app_touch(UP, -1, -1, now_us());
        log_shown = !log_shown;
        if (log_shown) show_log("Tap to go back. Hold for 4 seconds to start Linux.");
        else app_redraw();
    }
    if (touch_state == TOUCH_FAILED) {
        if (!failed_at) {
            failed_at = now_us();
            show_log("Touch did not start. Restarting in 30 seconds.");
        } else if (now_us() - failed_at > 30000000) leave_to = started_as == RUN_SLOT ? TO_LINUX : TO_OURS, leave("no touch");
        log_shown = 1;
    }
}

// Waits for the panel to begin a new frame. Unless steady, returns early when a touch needs an answer.
static void wait_frame(int steady) {
    uint64_t t0 = now_us();
    frame_signal(1);
    while (!frame_signal(0) && (steady || !urgent)) {
        if (now_us() - t0 > 60000) {
            late++;
            break;
        }
        poll();
    }
    idle_us += (uint32_t)(now_us() - t0);
}

// Part of a test run: the same picture over and over must come out the same every time.
static void stress(void) {
    uint32_t want = 0, bad = 0, rounds = 0, draw = 0, copy = 0;
    uint64_t began = now_us();
    while (now_us() - began < 3000000 || now_us() - began + 12000000 < test_us) {
        uint64_t t = now_us();
        gfx_clip(0, 0, W, H);
        gfx_gradient(0x203060, 0xa06040);
        for (int i = 0; i < 6; i++) gfx_round(40 + i % 3 * 400, 60 + i / 3 * 360, 360, 320, 44, 0x3d5afe + i * 0x102030, 200);
        gfx_text(F_CLOCK, W / 2, 500, CENTER, "12:34", 0xffffff, 230);
        draw += (uint32_t)(now_us() - t);
        t = now_us();
        gfx_copy(live, flipped);
        dsb();
        copy += (uint32_t)(now_us() - t);
        uint32_t sum = 0;
        for (int i = 0; i < W * H; i++) sum = (sum << 5 | sum >> 27) ^ pixels[i];
        if (!rounds++) want = sum;
        else if (sum != want) bad++;
        usb_poll();
        watchdog_kick();
    }
    klog("stress: %u pictures at %d MHz, %u different, draw %u us, copy %u us", rounds, mhz, bad, draw / rounds, copy / rounds);
    app_redraw();
}

#if TEST == 3
#define TEST_CRASH if (now_us() > 2000000) *(volatile int *)0x00000040 = 1;
#elif defined(HANG_AT) // to try the watchdog on the frame: KERNEL_FLAGS=-DHANG_AT=20000000
#define TEST_CRASH if (now_us() > HANG_AT) { aim(0); for (;;) {} }
#else
#define TEST_CRASH
#endif

static __attribute__((noreturn)) void run(void) {
    uint32_t pictures = 0, draw_us = 0, draw_max = 0, copy_us = 0;
    int how = started_as;
    static const char *const ways[4] = {"startup slot", "PC", "internet", "storage"};
    klog("this system came from the %s", ways[how]);
    kept_begin(how, (int)STAY[3], STAY[4]);
    if (how == RUN_SLOT) {
        store_open();
        if (!test_us) kept_start(*(volatile const uint32_t *)&build_time);
    }
    uint64_t report = now_us() + 10000000;
    flipped = app_turned();
    if (flipped) klog("upside down, as last time");
    app_start(opened_app >= 0 ? opened_app : HOME, now_us());
    int stressed = 0;
#if TEST >= 10
    wifi_report(0);
    if (TEST != 11) plat_join("first", TEST == 10 ? "a test password" : "another password");
#endif
    for (int first = 1;;) {
        TEST_CRASH
        watchdog_kick();
        poll();
#if TEST == 13
        const uint32_t *model_system = (const uint32_t *)MODEL_SYSTEM;
        static int fetched;
        if (how == RUN_SLOT && !fetched && now_us() > 1000000) fetched = 1, plat_run(model_system, (int)model_system[11] + 4);
        if (how != RUN_SLOT && now_us() > 3000000 && !leave_at && store_quiet()) leave("kept");
#endif
        if (test_us && !stressed && now_us() > 3000000) stressed = 1, bus_scan(), stress();
        if (log_shown) {
            urgent = 0;
            wait_frame(0);
            continue;
        }
        // An answer to a touch goes straight into the picture on show, unless Settings
        // asks for a smooth picture: quicker, but the panel may show half of it. Anything else
        // starts with a new frame, and then stays ahead of the panel's own scan.
        int answer = urgent;
        urgent = 0;
        uint64_t t = now_us();
        uint64_t shown_at = t;
        int drew = app_draw(t);
        uint32_t took = (uint32_t)(now_us() - t);
        if (!drew) wait_frame(0);
        else {
            if ((!answer || smooth) && !first) wait_frame(smooth);
            if (log_shown) continue;
            t = now_us();
            gfx_copy(live, flipped);
            // The screensaver moves in several places: all of them in the same frame, so that nothing stutters.
            for (int i = 0; i < 6 && saver_on() && app_draw(shown_at); i++) gfx_copy(live, flipped);
            dsb();
            uint64_t end = now_us();
            pictures++, draw_us += took, copy_us += (uint32_t)(end - t);
            if (took > draw_max) draw_max = took;
            if (press_at && answer) klog("answered in %u us (draw %u, copy %u)", (uint32_t)(end - press_at), took, (uint32_t)(end - t));
            if (first) klog("home screen up");
            first = 0;
        }
        if (answer && !urgent) press_at = 0;
        if (now_us() >= report) {
            report += 10000000;
            if (pictures) klog("%u pictures, draw %u us avg %u max, copy %u us, late %u", pictures, draw_us / pictures, draw_max,
                               copy_us / pictures, late);
            pictures = draw_us = draw_max = copy_us = 0;
        }
    }
}

static void measure_speed(void) {
    CP_W(1 | 4, 0, c9, c12, 0); // cycle counter on, from zero
    CP_W(1u << 31, 0, c9, c12, 1);
    isb();
    uint32_t a, b;
    CP_R(a, 0, c9, c13, 0);
    wait_us(2000);
    CP_R(b, 0, c9, c13, 0);
    mhz = (int)((b - a) / 2000);
}

void kmain(uint32_t *boot) {
#ifdef VIRT
    model_start();
#endif
    // Read once and wiped: after a failure they must not be there for the next one.
    if ((STAY[2] & 0xffffff00) == STARTED_AS) started_as = (int)(STAY[2] & 3);
    if (STAY[0] == 0x59415453 && STAY[1] < APPS) opened_app = (int)STAY[1];
    STAY[0] = STAY[2] = 0;
    aim(started_as != RUN_SLOT);
    watchdog_start();
    for (uint32_t i = 0; i < LOG_SIZE; i += 4) *(volatile uint32_t *)(LOG_AT + i) = 0;
    description = boot[2];
    klog("picoframe kernel. If it fails, %s starts", started_as == RUN_SLOT ? "Linux" : "the system in the slot");
#ifdef VIRT
    arith_check();
#endif
    klog("r0 %x machine %x hardware description %x", boot[0], boot[1], boot[2]);
    klog("cpsr %x sctlr %x, came from %x", boot[3], boot[4], boot[5]);

    uint32_t v;
    CP_R(v, 0, c14, c0, 0);
    if (v >= 1000000) ticks_per_us = v / 1000000;
    uint64_t a = ticks();
    for (volatile int i = 0; i < 100000; i++) {}
    if (ticks() == a) { // it is fed by the chip's own timer 5
        klog("timer stood still, starting it");
        wr(TIMER5 + 0x10, 0);
        wr(TIMER5, 0xffffffff);
        wr(TIMER5 + 4, 0xffffffff);
        dsb();
        wr(TIMER5 + 0x10, 1);
        dsb();
        a = ticks();
        for (volatile int i = 0; i < 100000; i++) {}
        if (ticks() == a) restart(started_as != RUN_SLOT); // nothing here works without time
    }
    boot_ticks = ticks();

    memory_on();
    klog("memory management and caches on, timer %u Hz", v);
    speed_up();
    measure_speed();
    klog("processor %d MHz, watchdog counting: %s", mhz, watchdog_runs() ? "yes" : "NO");
    pins_start();
    gfx_px = pixels;
    gfx_fill(0, 0, W, H, 0x101a38, 255);
    gfx_copy(live, 0);
    dsb();
    screen_start(live);
    screen_on = 1;
    frame_signal(1);
    a = now_us();
    while (!frame_signal(0) && now_us() - a < 100000) {}
    frame_signal(1);
    uint64_t b = now_us();
    while (!frame_signal(0) && now_us() - b < 100000) {}
    klog("screen frame every %u us", (uint32_t)(now_us() - b));
#ifndef VIRT
    dump("CRU", CRU, 0x160);
    dump("GRF", GRF, 0x200);
#endif
    run();
}
