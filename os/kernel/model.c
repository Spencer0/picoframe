// The frame's chips, played in software so that QEMU's plain ARM machine runs the same
// drivers as the frame. Built only with -DVIRT. It is strict: it stops with a message if a
// driver skips a step the real chips need. A script plays the finger and takes the pictures.
#ifdef VIRT
#include "hw.h"
#include "../core/gfx.h"

static int host(int op, void *arg) { // QEMU semihosting: files and exit on the PC
    register int r0 __asm__("r0") = op;
    register void *r1 __asm__("r1") = arg;
    __asm__ volatile("svc 0x123456" : "+r"(r0) : "r"(r1) : "memory", "lr");
    return r0;
}

static void save(const char *name, const void *data, int n) {
    int open[3] = {(int)name, 5, (int)strlen(name)}, f = host(1, open);
    int write[3] = {f, (int)data, n};
    if (f >= 0) host(5, write), host(2, &f);
}

static uint8_t disk[2305 * 512] __attribute__((aligned(4))); // our area; kept in a file, so a second run continues from it

static __attribute__((noreturn)) void stop(void) {
    save("disk.raw", disk, sizeof disk);
    save("kernel.log", (void *)LOG_AT, LOG_SIZE);
    host(0x18, (void *)0x20026);
    for (;;) {}
}

#define NEED(x) do { if (!(x)) { klog("MODEL line %d: " #x, __LINE__); stop(); } } while (0)

static uint32_t cru[128], grf[128], pmu[32], gpio[2], vop[256], shown[64], pwm[16], i2c[256];
static uint64_t vop_clear;

// ---- the script: seconds after touch works, finger position or -1 for none, picture name

static const struct { uint32_t ms; int x, y; const char *shot; } script[] = {
    {0, -1, 0, 0}, {300, -1, 0, "a_home"},
    {500, 200, 350, 0}, {620, 200, 350, "b_press"}, {700, -1, 0, 0}, {1200, -1, 0, "c_clock"},
    {1300, 60, 60, 0}, {1400, -1, 0, 0},                                                       // home
    {1700, 1000, 350, 0}, {1800, -1, 0, 0},                                                    // 2048
    {2100, 900, 400, 0}, {2130, 860, 400, 0}, {2160, 760, 400, 0}, {2200, 640, 400, "d_slide"}, {2260, -1, 0, 0},
    {2500, 900, 300, 0}, {2530, 900, 380, 0}, {2560, 900, 520, 0}, {2620, -1, 0, 0},
    {2900, 900, 400, 0}, {2930, 980, 400, 0}, {2960, 1090, 400, 0}, {3020, -1, 0, 0}, {3500, -1, 0, "e_2048"},
    {3600, 60, 60, 0}, {3700, -1, 0, 0}, {3900, 200, 650, 0}, {4000, -1, 0, 0}, {6200, -1, 0, "f_system"},
    {6300, 60, 60, 0}, {6400, -1, 0, 0}, {6600, 600, 350, 0}, {6700, -1, 0, 0}, {7000, -1, 0, "g_weather"},
    {7100, 60, 60, 0}, {7200, -1, 0, 0}, {7400, 600, 650, 0}, {7500, -1, 0, 0}, {7800, -1, 0, "h_code"},
    {7900, 60, 60, 0}, {8000, -1, 0, 0},
    {8100, -2, 0, 0}, {9300, -2, 0, "i_flipped"},                                              // turned over
    {9500, 1079, 449, 0}, {9600, -2, 0, 0}, {10000, -2, 0, "j_flip_clock"},                    // the clock card again
    {10100, -1, 0, 0}, {11200, 640, 400, 0}, {15400, 640, 400, "k_log"}, {15500, -1, 0, 0},    // a long hold
    {15700, 640, 400, 0}, {19900, -1, 0, 0}};                                                  // and another, to leave
static int at = -1;
static uint64_t start_us;

static void play(void) {
    if (!start_us) return;
    uint32_t ms = (uint32_t)((now_us() - start_us) / 1000);
    while (at + 1 < (int)(sizeof script / sizeof *script) && script[at + 1].ms <= ms) {
        at++;
        if (!script[at].shot) continue;
        char name[24] = "kernel_";
        int n = 7;
        for (const char *s = script[at].shot; *s; s++) name[n++] = *s;
        name[n] = '.', name[n + 1] = 'r', name[n + 2] = 'a', name[n + 3] = 'w', name[n + 4] = 0;
        NEED(shown[0x20 / 4] == SCREEN && shown[0x34 / 4] == 0x04ff031f && shown[0x30 / 4] == 800 && (shown[0] & 0x3f) == 1);
        save(name, (void *)shown[0x20 / 4], W * H * 4);
    }
    NEED(ms < 22000 || TEST);
}

// ---- touch chip and motion sensor

extern const uint8_t touch_fw[];
static uint8_t pages[256][128], motion[256];
static int reg, page_no, halted = 1, reset_seen, clears;

static void chip_write(int addr, const uint8_t *b, int n) {
    if (addr == 0x26) {
        reg = b[0];
        for (int i = 1; i < n; i++) motion[reg + i - 1] = b[i];
        return;
    }
    NEED(addr == 0x40 && reset_seen);
    reg = b[0];
    if (n == 1) return;
    if (reg == 0xf0) page_no = b[1];
    else if (reg < 0x80) {
        NEED(halted && clears >= 1);
        for (int i = 1; i < n; i++) {
            NEED(reg + i - 1 < 128);
            pages[page_no][reg + i - 1] = b[i];
        }
    } else if (reg == 0xe0) {
        halted = b[1] == 0x88;
        if (!halted && clears >= 2) { // running: the whole program must be there
            for (const uint8_t *f = touch_fw, *once = f; once; once = 0)
                for (int p = 0; p < 151; p++, f += 132)
                    for (int i = 0; i < 128; i++) NEED(f[1] == 0 && pages[f[0]][i] == f[4 + i]);
            if (!start_us) start_us = now_us();
        }
    } else if (reg == 0xbc) {
        NEED(n == 5);
        clears++;
    } else NEED(reg == 0x80 || reg == 0xe4);
}

// The chip loses its program five seconds in, and works again once it is given back.
static int stopped(void) {
    static int once;
    if (now_us() - start_us < 5000000 || once == 2) return 0;
    if (!once) once = 1;
    else if (reset_seen >= 2) once = 2;
    return once == 1;
}

static uint8_t chip_read(int addr, int i) {
    int r = reg + i;
    if (addr == 0x26) {
        int16_t v = at >= 0 && script[at].x == -2 ? 1010 * 16 : -1010 * 16; // Y, 4 spare bits below
        return r == 1 ? 0x13 : r == 4 ? (uint8_t)v : r == 5 ? (uint8_t)(v >> 8) : r >= 2 && r <= 7 ? 0 : motion[r];
    }
    NEED(addr == 0x40);
    if (r == 0xf0) return (uint8_t)page_no;
    if (halted || !start_us) return 0;
    if (r >= 0xb0 && r < 0xb4) return TEST == 2 && stopped() ? 0 : 0x5a;
    if (at < 0 || script[at].x < 0 || TEST == 8) return 0; // nobody touches it in a test run
    int x = script[at].x * 4 / 5, y = script[at].y * 4 / 5;
    if (r >= 0x84) r = 0x84 + (r - 0x84) % 4;
    return r == 0x80 ? 1 : r == 0x84 ? (uint8_t)y : r == 0x85 ? (uint8_t)(y >> 8) : r == 0x86 ? (uint8_t)x : r == 0x87 ? (uint8_t)(x >> 8 | 0x10) : 0;
}

// ---- I2C controller

static uint64_t due[8];
static uint8_t sent[256];
static int sent_n, open_, refused;

static void later(int bit, int bytes) {
    uint32_t div = (i2c[1] & 0xffff) + (i2c[1] >> 16) + 2; // 74.25 MHz / (8 * div)
    NEED(74250u / (8 * div) <= 400);
    due[bit] = now_us() + (uint32_t)(bytes * 9 * 8 * div * 100 / 7425) + 1;
}

static void i2c_wr(uint32_t a, uint32_t v) {
    NEED(!(cru[0xf0 / 4] >> 4 & 1) && (grf[0xa8 / 4] & 0xf) == 5);
    if (a == 0x1c) {
        for (int i = 0; i < 7; i++) if (v >> i & 1 && now_us() >= due[i]) due[i] = 0;
        return;
    }
    if (a == 0) {
        if (v & 8 && !(i2c[0] & 8)) {
            NEED(v & 1);
            open_ = 1, sent_n = refused = 0, later(4, 0);
        }
        if (v & 0x10 && !(i2c[0] & 0x10)) {
            NEED(open_ && !(v & 8));
            if (sent_n && !refused) chip_write(sent[0] >> 1, sent + 1, sent_n - 1);
            open_ = sent_n = 0, later(5, 0);
        }
    }
    if (a == 0x10) {
        NEED(open_ && !(i2c[0] & 8) && (i2c[0] >> 1 & 3) == 0 && v && v <= 32);
        for (uint32_t i = 0; i < v; i++) sent[sent_n++] = (uint8_t)(i2c[0x100 / 4 + i / 4] >> i % 4 * 8);
        NEED(!(sent[0] & 1));
        if ((TEST == 1 && sent[0] == 0x80) || (sent[0] != 0x80 && sent[0] != 0x4c)) due[6] = now_us(), refused = 1;
        else {
            static int deaf; // the motion sensor misses the first two questions, as on the frame
            if (sent[0] != 0x4c || ++deaf > 2) later(2, (int)v);
        }
    }
    if (a == 0x14) {
        NEED(open_ && !(i2c[0] & 8) && (i2c[0] >> 1 & 3) == 1 && v && v <= 32 && i2c[2] >> 24 == 1 && i2c[2] & 1 && !i2c[3]);
        for (int i = 0; i < 8; i++) i2c[0x200 / 4 + i] = 0;
        for (uint32_t i = 0; i < v; i++) i2c[0x200 / 4 + i / 4] |= (uint32_t)chip_read((i2c[2] & 0xff) >> 1, (int)i) << i % 4 * 8;
        later(3, (int)v + 1);
    }
    i2c[a / 4] = v;
}

static uint32_t i2c_rd(uint32_t a) {
    if (a != 0x1c) return i2c[a / 4];
    uint32_t v = 0;
    for (int i = 0; i < 7; i++) if (due[i] && now_us() >= due[i]) v |= 1u << i;
    return v;
}

// ---- storage chip and its controller

enum { MMC = 0x1021c000, AREA = 2711552 };
static uint32_t mmc[0x90 / 4], fifo[256], events;
static int fifo_in, fifo_out, writes;
static uint64_t data_due, busy_until;

static uint32_t mmc_status(void) { return (uint32_t)(fifo_in - fifo_out) << 17 | (now_us() < busy_until ? 1 << 9 : 0) | (fifo_in == fifo_out ? 4 : 0); }

static void mmc_wr(uint32_t a, uint32_t v) {
    NEED(!(cru[0xec / 4] & 1) && !(cru[0xd8 / 4] >> 14 & 1));
    if (a == 0x200) {
        NEED(fifo_in < 256);
        fifo[fifo_in++] = v;
        return;
    }
    NEED(a < 0x90);
    if (a == 0x44) {
        if (data_due && now_us() >= data_due) events |= 8, data_due = 0;
        events &= ~v;
        return;
    }
    if (a == 0 && v & 2) fifo_in = fifo_out = 0, v &= ~2u;
    if (a == 0x2c && v == 0x80202000) return;
    if (a == 0x2c) {
        uint32_t at = mmc[0x28 / 4];
        NEED(v >> 29 == 5 && !events && !data_due && now_us() >= busy_until && mmc[0x10 / 4] & 1);
        NEED(mmc[0x1c / 4] == 512 && mmc[0x20 / 4] == 512 && !(mmc[0] & 0x30) && !mmc[0x24 / 4]);
        mmc[0x30 / 4] = 0x900;
        v &= 0x1fffffff;
        if (TEST == 5) {
            events = 0x104;
            return;
        }
        if (v == 0x2351) {
            NEED(fifo_in == fifo_out);
            fifo_in = fifo_out = 0;
            for (int i = 0; i < 128; i++) fifo[i] = 0;
            if (at == 90112 || at == 114688) memcpy(fifo, "ANDROID!", 8);
            else {
                NEED(at >= AREA && at < AREA + 2305);
                memcpy(fifo, disk + (at - AREA) * 512, 512);
            }
            fifo_in = 128;
            events = 4, data_due = now_us() + 150;
        } else {
            NEED(v == 0x2758 && at >= AREA && at < AREA + 2305 && fifo_in == 128 && !fifo_out && TEST != 6);
            int cut = TEST == 7 && ++writes == 8; // half a sector, in the middle of the third save
            memcpy(disk + (at - AREA) * 512, fifo, cut ? 256 : 512);
            if (cut) {
                klog("MODEL: the power went");
                stop();
            }
            fifo_in = fifo_out = 0;
            events = 4, data_due = now_us() + 60, busy_until = now_us() + 600;
        }
        return;
    }
    mmc[a / 4] = v;
}

static uint32_t mmc_rd(uint32_t a) {
    if (a == 0x200) {
        NEED(fifo_out < fifo_in);
        uint32_t v = fifo[fifo_out++];
        if (fifo_out == fifo_in) fifo_in = fifo_out = 0;
        return v;
    }
    NEED(a < 0x100);
    if (a == 0x44) return events | (data_due && now_us() >= data_due ? 8 : 0);
    return a == 0x48 ? mmc_status() : a < 0x90 ? mmc[a / 4] : 0;
}

// ---- everything else

enum { FRAME_US = 29480 };
static uint32_t *find(uint32_t a, uint32_t *masked) {
    *masked = 0;
    if (a >= CRU && a < CRU + 0x200) return *masked = 1, &cru[(a - CRU) / 4];
    if (a >= GRF && a < GRF + 0x200) return *masked = 1, &grf[(a - GRF) / 4];
    if (a >= PMU && a < PMU + 0x80) return &pmu[(a - PMU) / 4];
    if (a >= PWM && a < PWM + 0x40) return &pwm[(a - PWM) / 4];
    if (a >= VOP && a < VOP + 0x400) return &vop[(a - VOP) / 4];
    if (a == GPIO2 || a == GPIO2 + 4) return &gpio[(a - GPIO2) / 4];
    klog("MODEL: no register at %x", a);
    stop();
}

void wr(uint32_t a, uint32_t v) {
    uint32_t masked;
    if (a >= WDT && a < WDT + 0x20) {
        NEED(!(cru[0xec / 4] >> 15 & 1));
        return;
    }
    if (a >= I2C && a < I2C + 0x400) return i2c_wr(a - I2C, v);
    if (a >= MMC && a < MMC + 0x400) return mmc_wr(a - MMC, v);
    uint32_t *p = find(a, &masked);
    if (a >= GPIO2 && a < GPIO2 + 0x100) NEED(!(cru[0xf0 / 4] >> 11 & 1));
    if (a == CRU + 0x104) {
        NEED(v == 0xeca8 && pmu[0x38 / 4] == 0x5242c300);
        klog("MODEL: restart into the working OS");
        stop();
    }
    if (a == VOP + 0x10) {
        if (v & 0x200) vop_clear = now_us() / FRAME_US;
        *p = v & 0xf0;
        return;
    }
    if (a == CRU || a == CRU + 4 || a == CRU + 0x48) NEED(!(cru[0x40 / 4] & 1)); // only while the processor does not use it
    if (a == CRU + 0x40 && v == 0x10001) NEED(cru[0] == 0x2054 && (cru[0x48 / 4] & 0xff) == 0x15);
    if (a == VOP + 0x308) vop[0x304 / 4] &= ~1u;
    if (a == VOP + 0x90) {
        NEED(!(vop[0x304 / 4] & 1));
        memcpy(shown, vop, sizeof shown);
    }
    *p = masked ? (*p & ~(v >> 16)) | (v & v >> 16) : v;
    if ((a == GPIO2 || a == GPIO2 + 4) && gpio[1] >> 18 & 1) {
        NEED(gpio[1] >> 13 & 1 && gpio[0] >> 13 & 1); // the pin that keeps the power on
        if (!(gpio[0] >> 18 & 1)) reset_seen += now_us() > 2000000 || !reset_seen, halted = 1, clears = 0;
    }
}

uint32_t rd(uint32_t a) {
    uint32_t masked;
    if (a >= I2C && a < I2C + 0x400) return i2c_rd(a - I2C);
    if (a >= MMC && a < MMC + 0x400) return mmc_rd(a - MMC);
    if (a == WDT + 8) return 0u - (uint32_t)now_us();
    if (a >= WDT && a < WDT + 0x20) return 0;
    if (a == GPIO2 + 0x50) {
        play();
        int ready = at >= 0 && script[at].x >= 0 && now_us() / 1000 % 10 < 2; // one pulse per reading
        return 1u << 14 | (uint32_t)ready << 19;
    }
    if (a == VOP + 0x10) return vop[4] | (now_us() / FRAME_US > vop_clear ? 2 : 0) | 4;
    return *find(a, &masked);
}

void model_start(void) {
    cru[0xec / 4] = cru[0xf0 / 4] = 0xffff; // every clock off, translation on, light off: the worst case
    cru[0xd8 / 4] = 0xffff;
    cru[0] = 0x304b, cru[1] = 0x1441, cru[0x40 / 4] = 0x1111, cru[0x44 / 4] = 0x2300, cru[0x48 / 4] = 0x1113;
    pwm[5] = 0x4d5, pwm[6] = 0x36e, pwm[7] = TEST == 8 ? 0 : 0xb;
    mmc[0] = 0x30, mmc[0x6c / 4] = 0x5342270a, mmc[0x18 / 4] = 0x10000, mmc[0x24 / 4] = 0x280c;
    int open[3] = {(int)"disk.raw", 1, 8}, f = host(1, open);
    int read[3] = {f, (int)disk, sizeof disk};
    if (f >= 0) host(6, read), host(2, &f);
    if (TEST == 8) memcpy(disk + 2048 * 512, "FROSLOG!\0\0\0\0\5", 13);
    if (TEST == 6) disk[5 * 32 * 512 + 100] = 7;
    vop[0x304 / 4] = 1;
    vop[0] = 0x3a;
    grf[0xcc / 4] = grf[0xd0 / 4] = 0x5555;
}
#endif
