// The frame's own hardware: screen, touch, motion sensor, power button, watchdog.
// Register use follows the maker's Linux, read with the notes in docs/KERNEL.md.
#include "hw.h"
#include "../core/app.h"
#include "../core/gfx.h"

void dump(const char *name, uint32_t base, int bytes) {
    klog("registers %s", name);
    for (int i = 0; i < bytes; i += 16)
        klog("%x: %x %x %x %x", base + i, rd(base + i), rd(base + i + 4), rd(base + i + 8), rd(base + i + 12));
}

// Most CRU and GRF registers take a mask of the bits to change in the upper half.
static void change(uint32_t reg, uint32_t mask, uint32_t bits) { wr(reg, mask << 16 | bits); }

// ---- processor speed -----------------------------------------------------

// U-Boot leaves the processor at 600 MHz but its supply at 1.25 V. The maker's table allows
// 1008 MHz from 1.20 V. Changes nothing unless all of that is as expected.
void speed_up(void) {
    uint32_t period = rd(PWM + 0x14), duty = rd(PWM + 0x18);
    // The supply follows the pulse width: 1.45 V less 2.8 mV for each percent.
    int mv = period && duty <= period ? 1450 - (int)(duty * 280 / period) : 0;
    if (!(rd(PWM + 0x1c) & 1) || mv < 1200 || mv > 1300 || rd(CRU) != 0x304b || (rd(CRU + 4) & 0x13ff) != 0x1041 ||
        (rd(CRU + 0x44) & 0x9f) || !(rd(CRU + 0x40) & 1)) {
        klog("processor speed left alone: %d mV, clock %x %x", mv, rd(CRU), rd(CRU + 4));
        return;
    }
    change(CRU + 0x40, 1, 0);             // on the plain 24 MHz while its clock changes
    dsb();
    change(CRU + 0x48, 0xff, 0x15);       // what hangs off it, divided for the higher speed
    change(CRU, 0x7fff, 2 << 12 | 84);    // 24 MHz * 84 / 2
    dsb();
    wait_us(5);
    int ok = 0;
    for (uint64_t t = now_us() + 3000; !ok && now_us() < t;) ok = rd(CRU + 4) >> 10 & 1;
    if (!ok) { // back as it was
        change(CRU, 0x7fff, 0x304b);
        change(CRU + 0x48, 0xff, 0x13);
        wait_us(2000);
    }
    change(CRU + 0x40, 1, 1);
    dsb();
    klog("processor clock %s, supply %d mV", ok ? "raised" : "did not settle, put back", mv);
}

// ---- restart and watchdog ------------------------------------------------

// U-Boot reads this after a restart, also one by the watchdog: the main slot, where we are, or the
// spare one, where Linux is. Without power it is forgotten, and the main slot starts.
void aim(int ours) {
    wr(PMU + 0x38, ours ? 0x5242c300 : 0x5242c303);
    wr(PMU + 0x3c, 0);
    dsb();
}

void restart(int ours) {
    aim(ours);
    wr(CRU + 0x40, 0x11010000); // clocks to the slow crystal first
    dsb();
    wr(CRU + 0x104, 0xeca8);
    dsb();
    for (;;) {}
}

void watchdog_kick(void) { wr(WDT + 0xc, 0x76); }

void watchdog_start(void) {
    change(CRU + 0xec, 1u << 15, 0); // its clock on
    dsb();
    wr(WDT + 4, 0xff);               // longest wait: 2^31 ticks, 29 s at 74.25 MHz
    wr(WDT, (rd(WDT) & ~2u) | 1);    // restart at once when it runs out
    watchdog_kick();
    dsb();
}

int watchdog_runs(void) {
    uint32_t a = rd(WDT + 8);
    wait_us(100);
    return rd(WDT + 8) != a;
}

// ---- pins ----------------------------------------------------------------

enum { TOUCH_RESET = 1 << 18, TOUCH_READY = 1 << 19, POWER_KEY = 1 << 14, STAY_ON = 1 << 13 };

static void pin(uint32_t bit, int level) {
    wr(GPIO2, level ? rd(GPIO2) | bit : rd(GPIO2) & ~bit);
    wr(GPIO2 + 4, rd(GPIO2 + 4) | bit);
}

void pins_start(void) {
    change(CRU + 0xf0, 1u << 4 | 1u << 9 | 1u << 11, 0); // clocks for I2C0, GPIO0 and GPIO2
    dsb();
    change(GRF + 0xcc, 0xf << 10, 0); // GPIO2 B5, B6 and C2, C3 as plain pins
    change(GRF + 0xd0, 0xf << 4, 0);
    pin(STAY_ON, 1);                  // Linux holds this high; low switches the frame off
    wr(GPIO2 + 4, rd(GPIO2 + 4) & ~(TOUCH_READY | POWER_KEY));
    change(GRF + 0xa8, 0xf, 5);       // GPIO0 A0, A1 as the I2C0 bus
    dsb();
}

int button(void) {
    static uint64_t since;
    static int seen_up, down, told;
    int now = !(rd(GPIO2 + 0x50) & POWER_KEY);
    uint64_t t = now_us();
    if (!now) seen_up = 1;
    if (!seen_up) return 0; // held or misread since the start
    if (now != down) {
        if (!since) since = t;
        if (t - since < 30000) return 0;
        down = now;
        since = now ? t : 0;
        int tap = !now && !told;
        told = 0;
        return tap;
    }
    if (!down) since = 0;
    else if (!told && since && t - since > 1500000) {
        told = 1;
        return 2;
    }
    return 0;
}

// ---- screen --------------------------------------------------------------

// U-Boot has the panel running and showing the maker's logo. Take over the picture only.
void screen_start(uint32_t *picture) {
    dump("VOP", VOP, 0xe0);
    dump("VOP memory unit", VOP + 0x300, 0x20);
    dump("backlight and voltages", PWM, 0x40);
    if (rd(VOP + 0x304) & 1) {
        klog("turning off the screen's address translation");
        wr(VOP + 0x308, 1);
        wait_us(1000);
    }
    // One full-screen window of 32-bit pixels, no scaling, as Linux sets it.
    wr(VOP + 0x40, 0x10001000);
    wr(VOP + 0x44, 0x10001000);
    wr(VOP + 0x30, (rd(VOP + 0x30) & 0xe000e000) | H);
    wr(VOP + 0x34, (H - 1) | (W - 1) << 16);
    wr(VOP + 0x38, (H - 1) | (W - 1) << 16);
    wr(VOP + 0x3c, 40 | 16 << 16);
    wr(VOP + 0x10, (rd(VOP + 0x10) & ~0xff0u) | 0xf70);
    wr(VOP, (rd(VOP) & ~(1u << 30 | 1u << 26 | 0x4803f)) | 1);
    wr(VOP + 0x20, (uint32_t)picture);
    dsb();
    wr(VOP + 0x90, 1); // all of it takes effect at the next frame
    if (!(rd(PWM + 0xc) & 1)) {
        klog("backlight was off, turning it on");
        change(CRU + 0xec, 1u << 10, 0);
        change(GRF + 0xb4, 3 << 4, 1 << 4); // GPIO0 D2 as PWM0
        wr(PWM + 0xc, 0x40);
        wr(PWM + 8, 1114);
        wr(PWM + 4, 1856); // 25 us at 74.25 MHz, lit 60% of the time
        wr(PWM, 0);
        dsb();
        wr(PWM + 0xc, 0xb);
    }
}

int frame_signal(int forget) {
    int seen = rd(VOP + 0x10) >> 1 & 1;
    if (forget) wr(VOP + 0x10, (rd(VOP + 0x10) & ~0xff0u) | 0x270);
    return seen;
}

// ---- I2C bus 0: touch and motion sensor ----------------------------------

enum { CON = I2C, CLKDIV = I2C + 4, MRXADDR = I2C + 8, MRXRADDR = I2C + 0xc, MTXCNT = I2C + 0x10, MRXCNT = I2C + 0x14,
       IEN = I2C + 0x18, IPD = I2C + 0x1c, TXDATA = I2C + 0x100, RXDATA = I2C + 0x200 };
enum { SENT = 4, RECEIVED = 8, STARTED = 0x10, STOPPED = 0x20, REFUSED = 0x40 };
static uint32_t bus_us; // how long the last write's bytes took

static int bus_wait(uint32_t what) {
    for (uint64_t t = now_us() + 30000;;) {
        uint32_t s = rd(IPD);
        if (s & REFUSED) {
            wr(IPD, REFUSED);
            return -1;
        }
        if (s & what) {
            wr(IPD, what);
            return 0;
        }
        if (now_us() > t) return -2;
    }
}

static int bus_begin(int mode) {
    wr(IEN, 0);
    wr(IPD, 0x7f);
    wr(CON, 1 | mode << 1 | 8 | 0x20);
    int e = bus_wait(STARTED);
    wr(CON, rd(CON) & ~8u);
    return e;
}

static int bus_end(int e) {
    wr(CON, rd(CON) | 0x10);
    if (bus_wait(STOPPED) && !e) e = -3;
    wr(CON, 0);
    wr(IPD, 0x7f);
    return e;
}

static int bus_write(int addr, int reg, const void *data, int n) {
    const uint8_t *p = data;
    int e = bus_begin(0), total = n + 2;
    uint64_t t = now_us();
    for (int at = 0; !e && at < total;) {
        int k = total - at > 32 ? 32 : total - at;
        uint32_t w[8] = {0};
        for (int i = 0; i < k; i++, at++) w[i >> 2] |= (uint32_t)(at ? at > 1 ? p[at - 2] : reg : addr << 1) << (i & 3) * 8;
        for (int i = 0; i < (k + 3) / 4; i++) wr(TXDATA + i * 4, w[i]);
        dsb();
        wr(MTXCNT, k);
        e = bus_wait(SENT);
    }
    bus_us = (uint32_t)(now_us() - t);
    return bus_end(e);
}

static int bus_read(int addr, int reg, void *data, int n) { // up to 32 bytes
    int e = bus_write(addr, reg, 0, 0);
    if (e) return e;
    wr(MRXADDR, addr << 1 | 1 | 1 << 24);
    wr(MRXRADDR, 0);
    e = bus_begin(1);
    if (!e) {
        wr(MRXCNT, n);
        e = bus_wait(RECEIVED);
    }
    uint32_t w = 0;
    for (int i = 0; !e && i < n; i++) {
        if (!(i & 3)) w = rd(RXDATA + i);
        ((uint8_t *)data)[i] = (uint8_t)(w >> (i & 3) * 8);
    }
    return bus_end(e);
}

static void bus_speed(int ticks) { wr(CLKDIV, (uint32_t)(ticks / 2 - 1) << 16 | (uint32_t)(ticks - ticks / 2 - 1)); }

// The bus clock depends on what U-Boot chose, so time a slow transfer and work it out.
enum { SLOW = 376 };
static void bus_tune(uint32_t us) { // for three bytes
    int mhz = us ? 27 * 8 * SLOW / (int)us : 0;
    if (mhz < 20 || mhz > 310) mhz = 150;
    int ticks = (mhz * 1000 + 2799) / 2800 + 1; // just under 350 kHz; the limit is 400
    bus_speed(ticks);
    klog("I2C input clock about %d MHz, using %d ticks a bit", mhz, ticks * 8);
}

// ---- touch: GSL3673 ------------------------------------------------------

enum { GSL = 0x40 };
// The motion sensor is at 0x26 in Linux but was at 0x27 in our kernel, so both are tried.
static int motion_addr = 0x27;
int touch_state = TOUCH_STARTING;
static int motion_ok, motion_tries;
static uint64_t motion_at; // when to try starting it again
extern const uint8_t touch_fw[], touch_fw_end[]; // pages of: 32-bit page number, 128 bytes

static int gsl1(int reg, uint8_t v) { return bus_write(GSL, reg, &v, 1); }

static void motion_start(void) {
    static const uint8_t set[][3] = {{0x00, 0x24, 0x24}, {0x0f, 0x03, 0x00}, {0x11, 0xff, 0x3e}, {0x10, 0xff, 0x09},
        {0x17, 0xff, 0x00}, {0x1a, 0xff, 0x00}, {0x7f, 0xff, 0x83}, {0x7f, 0xff, 0x69}, {0x7f, 0xff, 0xbd},
        {0x20, 0x0f, 0x05}, {0x11, 0x80, 0x00}};
    uint8_t id = 0, v;
    int e = bus_read(motion_addr, 1, &id, 1);
    for (unsigned i = 0; !e && i < sizeof set / sizeof *set; i++) {
        e = bus_read(motion_addr, set[i][0], &v, 1);
        v = (v & ~set[i][1]) | set[i][2];
        if (!e) e = bus_write(motion_addr, set[i][0], &v, 1);
        if (!i) wait_us(6000);
    }
    motion_ok = !e && id == 0x13;
    motion_at = now_us() + 200000;
    motion_tries++;
    if (motion_ok || motion_tries <= 3 || motion_tries == 25)
        klog("motion sensor at %x, id %x: %s, try %d, error %d", motion_addr, id, motion_ok ? "ok" : "no answer", motion_tries, e);
    if (!motion_ok) motion_addr ^= 1;
}

int tilt_read(int *up) {
    static uint64_t next;
    static int logged;
    uint64_t t = now_us();
    int16_t v[3];
    if (!motion_ok || t < next) return 0;
    next = t + 100000;
    if (bus_read(motion_addr, 2, v, 6)) return 0;
    if (logged < 3) klog("motion %d %d %d", v[0] >> 4, v[1] >> 4, v[2] >> 4), logged++;
    *up = -(v[1] >> 4) * 1000 / 1024;
    return 1;
}

// Starts the chip a piece at a time, so the screen stays alive. 1 when finished.
static int gsl_step(void) {
    static int line, tries;
    static uint64_t until, began;
    static const uint8_t *fw;
    uint8_t b[4] = {0};
    int e = 0;
#define PAUSE(ms) do { until = now_us() + (ms) * 1000; line = __LINE__; return 0; case __LINE__:; } while (0)
#define DO(x) if ((e = (x))) goto fail
    if (now_us() < until) return 0;
    switch (line) {
    case 0:;
        began = now_us();
        pin(TOUCH_RESET, 0);
        PAUSE(20);
        pin(TOUCH_RESET, 1);
        PAUSE(20);
        bus_speed(SLOW);
        uint32_t best = 0; // anything that interrupts a measurement only makes it longer
        for (int i = 0; i < 4; i++) {
            DO(gsl1(0xf0, 0x12));
            if (!best || bus_us < best) best = bus_us;
        }
        bus_tune(best);
        DO(bus_read(GSL, 0xf0, b, 1));
        if (b[0] != 0x12) klog("touch chip answered %x", b[0]);
        DO(gsl1(0xe0, 0x88));
        PAUSE(20);
        DO(gsl1(0x80, 0x03));
        PAUSE(5);
        DO(gsl1(0xe4, 0x04));
        PAUSE(5);
        DO(gsl1(0xe0, 0x00));
        PAUSE(20);
        DO(gsl1(0xe0, 0x88));
        PAUSE(6);
        DO(gsl1(0xe4, 0x04));
        PAUSE(6);
        DO(bus_write(GSL, 0xbc, b, 4));
        PAUSE(6);
        for (fw = touch_fw; fw < touch_fw_end; fw += 132) {
            DO(bus_write(GSL, 0xf0, fw, 4));
            DO(bus_write(GSL, 0, fw + 4, 128));
            PAUSE(0);
        }
        DO(gsl1(0xe0, 0x00));
        PAUSE(6);
        DO(gsl1(0xe0, 0x88));
        PAUSE(6);
        DO(gsl1(0xe4, 0x04));
        PAUSE(6);
        DO(bus_write(GSL, 0xbc, b, 4));
        PAUSE(6);
        DO(gsl1(0xe0, 0x00));
        PAUSE(40);
        DO(bus_read(GSL, 0xb0, b, 4));
        klog("touch check %x %x %x %x after %u ms", b[0], b[1], b[2], b[3], (uint32_t)(now_us() - began) / 1000);
        for (int i = 0; i < 4; i++) if (b[i] != 0x5a) e = -9;
        if (e) goto fail;
        line = tries = 0;
        touch_state = TOUCH_OK;
        return 1;
    }
fail:
    klog("touch start failed at step %d, error %d", line, e);
    line = 0;
    until = now_us() + 100000;
    if (++tries >= 4) {
        tries = 0;
        touch_state = TOUCH_FAILED;
        return 1;
    }
    return 0;
}

// Follows one finger. The chip's own numbers are used as they come: the maker's code
// smooths them, which holds movement back by several readings.
static void gsl_read(uint64_t t) {
    static int down, x, y, ignoring;
    static uint64_t gone;
    uint8_t b[24];
    if (bus_read(GSL, 0x80, b, 8) || b[0] > 10) return;
    int n = b[0] > 5 ? 5 : b[0];
    if (n > 1 && bus_read(GSL, 0x80, b, 4 + n * 4)) return;
    if (!n) {
        ignoring = 0;
        if (!down) return;
        if (!gone) gone = t; // one empty reading can be a glitch
        else if (t - gone > 9000) {
            down = 0;
            on_touch(UP, x, y, t);
        }
        return;
    }
    gone = 0;
    if (ignoring) return;
    int bx = 0, by = 0, best = 1 << 30;
    for (int i = 0; i < n; i++) { // the finger nearest to where ours was
        int px = ((b[6 + i * 4] | b[7 + i * 4] << 8) & 0xfff) * 5 / 4, py = ((b[4 + i * 4] | b[5 + i * 4] << 8) & 0xfff) * 5 / 4;
        px = px >= W ? W - 1 : px;
        py = py >= H ? H - 1 : py;
        int d = down ? (px - x) * (px - x) + (py - y) * (py - y) : i;
        if (d < best) best = d, bx = px, by = py;
    }
    if (!down) {
        down = 1;
        on_touch(DOWN, x = bx, y = by, t);
    } else if (best > 300 * 300) { // ours was lifted while another stayed
        down = 0;
        ignoring = 1;
        on_touch(UP, x, y, t);
    } else if (best) on_touch(MOVE, x = bx, y = by, t);
}

// For test runs: who answers on the bus.
void bus_scan(void) {
    int n = 0;
    for (int a = 8; a < 0x78; a++) {
        uint8_t v = 0;
        if (!bus_read(a, a == GSL ? 0xb0 : 1, &v, 1)) klog("bus: %x answers, register 1 is %x", a, v), n++;
    }
    klog("bus: %d answered", n);
}

void touch_poll(void) {
    static uint64_t next, check;
    static int was_ready, bad;
    if (touch_state == TOUCH_FAILED) return;
    if (touch_state == TOUCH_STARTING) {
        if (gsl_step()) motion_tries = 0, motion_start();
        return;
    }
    // The chip raises its line for each reading. Also ask now and then, in case the
    // line is missed while drawing.
    uint64_t t = now_us();
    if (!motion_ok && motion_tries < 25 && t >= motion_at) motion_start();
    int ready = !!(rd(GPIO2 + 0x50) & TOUCH_READY), edge = ready && !was_ready;
    was_ready = ready;
    if (edge || t >= next) {
        next = t + 10000;
        gsl_read(t);
    }
    if (t >= check) {
        uint8_t b[4] = {0};
        check = t + 2000000;
        if (!bus_read(GSL, 0xb0, b, 4) && (b[0] & b[1] & b[2] & b[3]) == 0x5a) bad = 0;
        else if (++bad == 2) {
            klog("touch chip stopped, starting it again");
            bad = 0;
            touch_state = TOUCH_STARTING;
        }
    }
}
