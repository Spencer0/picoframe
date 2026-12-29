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

// Our area; kept in a file, so a second run continues from it. In a place of its own, so that it also
// outlives a kernel starting the next one. Only the test of that keeps all of it in the file.
enum { SECTORS = 4096 + 2 * 16384, IN_FILE = TEST == 13 ? SECTORS : 2305 };
static uint8_t *const disk = (uint8_t *)0x5a000010;
static uint32_t *const disk_read = (uint32_t *)0x5a000000;
extern char _start[];

static __attribute__((noreturn)) void stop(void) {
    save("disk.raw", disk, IN_FILE * 512);
    save("kernel.log", (void *)LOG_AT, LOG_SIZE);
    host(0x18, (void *)0x20026);
    for (;;) {}
}

#define NEED(x) ((x) ? (void)0 : (klog("MODEL line %d: %s", __LINE__, #x), stop()))

static uint32_t cru[128], grf[192], pmu[32], gpio[2], vop[256], shown[64], pwm[16], i2c[256];
static uint64_t vop_clear;

// ---- the script: seconds after touch works, finger position or -1 for none, picture name

static const struct { uint32_t ms; int x, y; const char *shot; } script[] = {
    {0, -1, 0, 0}, {300, -1, 0, "a_home"},
    {500, 487, 350, 0}, {620, 487, 350, "b_press"}, {700, -1, 0, 0}, {1200, -1, 0, "c_clock"},
    {1300, 60, 60, 0}, {1400, -1, 0, 0},                                                       // home
    {1700, 1097, 350, 0}, {1800, -1, 0, 0},                                                    // 2048
    {2100, 900, 400, 0}, {2130, 860, 400, 0}, {2160, 760, 400, 0}, {2200, 640, 400, "d_slide"}, {2260, -1, 0, 0},
    {2500, 900, 300, 0}, {2530, 900, 380, 0}, {2560, 900, 520, 0}, {2620, -1, 0, 0},
    {2900, 900, 400, 0}, {2930, 980, 400, 0}, {2960, 1090, 400, 0}, {3020, -1, 0, 0}, {3500, -1, 0, "e_2048"},
    {3600, 60, 60, 0}, {3700, -1, 0, 0}, {3900, 200, 650, 0}, {4000, -1, 0, 0}, {6200, -1, 0, "f_system"},
    {6300, 60, 60, 0}, {6400, -1, 0, 0}, {6600, 792, 350, 0}, {6700, -1, 0, 0}, {7000, -1, 0, "g_weather"},
    {7100, 60, 60, 0}, {7200, -1, 0, 0}, {7400, 487, 650, 0}, {7500, -1, 0, 0}, {7800, -1, 0, "h_code"},
    {7900, 60, 60, 0}, {8000, -1, 0, 0},
    {8100, -2, 0, 0}, {9300, -2, 0, "i_flipped"},                                              // turned over
    {9500, 792, 449, 0}, {9600, -2, 0, 0}, {10000, -2, 0, "j_flip_clock"},                    // the clock card again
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

extern const uint8_t touch_fw[], wifi_fw[];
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
    if (at < 0 || script[at].x < 0 || TEST == 8 || TEST == 9 || TEST == 13) return 0; // nobody touches it in a test run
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
                NEED(at >= AREA && at < AREA + SECTORS);
                memcpy(fifo, disk + (at - AREA) * 512, 512);
            }
            fifo_in = 128;
            events = 4, data_due = now_us() + 150;
        } else {
            NEED(v == 0x2758 && at >= AREA && at < AREA + SECTORS && fifo_in == 128 && !fifo_out && TEST != 6);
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

// ---- the USB controller, and with TEST 9 a PC that speaks adb

static uint32_t usb[0x400], usb_flags, in_left[2], in_have[2], rx_status, rx_words, rx_at, rx_data[128];
static uint8_t in_data[2][512 + 4], heard[4200], ask[24][600], body_[4100];
static const uint8_t *ask_from[24]; // ask[i], or somewhere larger
#define LIFE (*(volatile uint32_t *)0x5f200000) // outside the kernel: 0, then 1 in the kernel that was sent over
static uint32_t file_at, file_n;
static int rx_waiting, ask_len[24], ask_in, ask_out, usb_there, step, heard_n, msg_have, phase, log_bytes;
#define EN(r) (usb[(r) / 4] >> 31)

static void rx_push(uint32_t what, uint32_t ep, const void *p, uint32_t n) {
    NEED(!rx_waiting && rx_at == rx_words);
    memcpy(rx_data, p, n);
    rx_status = what << 17 | n << 4 | ep, rx_words = (n + 3) / 4, rx_at = 0, rx_waiting = 1;
}

static void pc_send(const void *p, int n) {
    int k = ask_in++ % 24;
    NEED(ask_in - ask_out <= 24);
    if (n <= 600) memcpy(ask[k], p, (size_t)n), p = ask[k];
    ask_from[k] = p, ask_len[k] = n;
}

static void pc_msg(const char *cmd, uint32_t a, uint32_t b, const void *p, uint32_t n) {
    uint32_t m[6] = {0, a, b, n, 0, 0};
    memcpy(m, cmd, 4);
    m[5] = ~m[0];
    for (uint32_t i = 0; i < n; i++) m[4] += ((const uint8_t *)p)[i];
    pc_send(m, 24);
    if (n) pc_send(p, (int)n);
}

static void pc_open(uint32_t id, const char *what) { pc_msg("OPEN", id, 0, what, strlen(what) + 1); }

static int is(const void *a, const char *b) {
    for (const char *p = a; *b; p++, b++) if (*p != *b) return 0;
    return 1;
}

static void pc_file(uint32_t id) { // the next piece of the kernel to start: the very file this one came from
    uint8_t *f = (uint8_t *)0x62000000;
    if (!file_n) {
        int open[3] = {(int)"test9.bin", 1, 9}, h = host(1, open);
        int read[3] = {h, (int)f, 0x400000};
        file_n = h < 0 ? 0 : 0x400000 - (uint32_t)host(6, read);
        host(2, &h);
        NEED(file_n > 1000000);
        for (int i = 14; i < 18; i += 2) memset(f + ((uint32_t *)f)[i], 0, ((uint32_t *)f)[i + 1]); // as built on GitHub
        uint32_t sum = crc32(f, file_n);
        memcpy(f + file_n, &sum, 4);
        file_n += 4;
    }
    uint32_t n = file_n - file_at < 4096 ? file_n - file_at : 4096;
    if (n) pc_msg("WRTE", 6, id, f + file_at, n);
    else LIFE = 1, pc_msg("CLSE", 6, id, 0, 0);
    file_at += n;
}

static void pc_heard(const uint32_t *m, const char *b) { // one whole message from the frame
    uint32_t sum = 0;
    for (uint32_t i = 0; i < m[3]; i++) sum += (uint8_t)b[i];
    NEED(sum == m[4] && m[5] == ~m[0]);
    if (is(m, "CNXN")) {
        NEED(phase++ == 0 && is(b, "device::") && m[2] == 4096);
        return pc_open(1, "shell:touch 200 350");
    }
    if (is(m, "WRTE")) pc_msg("OKAY", m[2], m[1], 0, 0);
    if (is(m, "WRTE") && m[2] == 1) NEED(is(b, "ok"));
    if (is(m, "WRTE") && m[2] == 2) log_bytes += (int)m[3];
    if (is(m, "OKAY") && m[2] == 3 && phase == 3) {
        phase++;
        static const char push[] = "STAT\x0d\0\0\0/x/bridge.keySEND\x13\0\0\0/x/bridge.key,33152DATA\x04\0\0\0abc\nDONE\0\0\0\0";
        pc_msg("WRTE", 3, m[1], push, sizeof push - 1);
    }
    if (is(m, "WRTE") && m[2] == 3) {
        NEED(m[3] == 24 && is(b, "STAT") && is(b + 16, "OKAY"));
        pc_msg("WRTE", 3, m[1], "QUIT\0\0\0", 8);
    }
    if (is(m, "CLSE")) {
        if (m[2] == 1) NEED(phase++ == 1), pc_open(2, "shell:log");
        if (m[2] == 2) NEED(phase++ == 2 && log_bytes > 1000), pc_open(3, "sync:");
        if (m[2] == 3) NEED(phase++ == 4), pc_open(4, "reverse:forward:tcp:7777;tcp:7777");
        if (m[2] == 4) NEED(phase++ == 5);
    }
    if (is(m, "OPEN")) NEED(phase++ == 6 && is(b, "tcp:7777") && m[3] == 9), pc_msg("OKAY", 100, m[1], 0, 0);
    if (is(m, "WRTE") && m[2] == 100 && phase > 7) NEED(is(b, "HIST\n"));
    else if (is(m, "WRTE") && m[2] == 100) {
        NEED(phase++ == 7 && is(b, "KEY abc\n"));
        static const char hi[] = "OK\nTM 1900000000 -3600\nAI Ready\n";
        pc_msg("WRTE", 100, m[1], hi, sizeof hi - 1);
    }
    if (is(m, "OKAY") && m[2] == 100 && phase == 8) phase++, klog("MODEL: the PC is done with %s", !LIFE ? "the first kernel" : touch_fw[0] == 2 && wifi_fw[0] == 0x5a && wifi_fw[65140] == 0x5a ? "the kernel it sent" : "a kernel without its chips' programs"), pc_open(6, LIFE ? "reboot:recovery" : "exec:run");
    if (is(m, "OKAY") && m[2] == 6 && !LIFE) pc_file(m[1]);
}

static void pc_setup(uint32_t a, uint32_t b) {
    uint32_t s[2] = {a, b};
    NEED(EN(0xb00)); // it must be listening
    rx_push(6, 0, s, 8);
    heard_n = 0;
}

static void pc_poll(void) {
    static uint64_t next;
    static int setup_end;
    if (TEST != 9 || !usb_there || now_us() < next) return;
    next = now_us() + 50;
    if (rx_waiting || rx_at < rx_words) return;
    if ((rx_status >> 17 & 15) == 6 && !setup_end) {
        setup_end = 1;
        rx_push(4, 0, 0, 0);
        return;
    }
    if (setup_end) {
        setup_end = 0, rx_status = 0, usb[0xb08 / 4] |= 8;
        return;
    }
    // Packets from the frame.
    for (int i = 0; i < 2; i++) {
        uint32_t r = i ? 0x920 : 0x900, size = i ? 512 : 64, n = in_left[i] < size ? in_left[i] : size;
        if (!EN(r) || in_have[i] < n) continue;
        if (!i) {
            memcpy(heard + heard_n, in_data[0], n), heard_n += (int)n;
            if (!n) heard_n = -1;
        } else for (uint32_t k = 0; k < n; k++) {
            static uint32_t m[6];
            if (msg_have < 24) ((uint8_t *)m)[msg_have++] = in_data[1][k];
            else body_[msg_have++ - 24] = in_data[1][k];
            if (msg_have >= 24) NEED(m[3] <= 4096);
            if (msg_have >= 24 && msg_have == 24 + (int)m[3]) {
                NEED(k == n - 1); // the body travels apart from the header
                msg_have = 0;
                pc_heard(m, (char *)body_);
                memset(body_, 0, 64);
            }
        }
        in_left[i] -= n, in_have[i] = 0;
        if (!in_left[i]) usb[r / 4] &= ~(1u << 31), usb[r / 4 + 2] |= 1;
        return;
    }
    // Packets to the frame.
    static int ended;
    if (ended) {
        ended = 0, usb[0xb40 / 4] &= ~(1u << 31);
        rx_push(3, 2, 0, 0);
        return;
    }
    if (ask_out < ask_in && EN(0xb40)) {
        int k = ask_out % 24, n = ask_len[k] > 512 ? 512 : ask_len[k];
        rx_push(2, 2, ask_from[k], (uint32_t)n);
        ask_len[k] -= n, ask_from[k] += n;
        if (!ask_len[k]) ask_out++, ended = 1;
        return;
    }
    // Finding out what was plugged in.
    if (step == 0) usb_flags |= 1 << 12, step++;
    else if (step == 1 && !(usb_flags >> 12 & 1)) usb_flags |= 1 << 13, step++;
    else if (step == 2 && !(usb_flags >> 13 & 1)) pc_setup(0x01000680, 0x00400000), step++;
    else if (step == 3 && heard_n == 18) {
        NEED(heard[8] == 7 && heard[9] == 0x22 && heard[10] == 6);
        pc_setup(0x00050500, 0), step++;
    } else if (step == 4 && heard_n == -1) {
        NEED((usb[0x800 / 4] >> 4 & 127) == 5);
        pc_setup(0x02000680, 0x00ff0000), step++;
    } else if (step == 5 && heard_n == 32) {
        NEED(heard[14] == 0xff && heard[15] == 0x42 && heard[20] == 0x81 && heard[27] == 2 && heard[23] == 2);
        pc_setup(0x0f000680, 0x00050000), step++; // something it does not have
    } else if (step == 6 && usb[0x900 / 4] >> 21 & 1 && EN(0xb00)) pc_setup(0x00010900, 0), step++, usb[0x900 / 4] &= ~(1u << 21);
    else if (step == 7 && heard_n == -1) step++, pc_msg("CNXN", 0x01000001, 1 << 20, "host::features=x", 16);
}

static void usb_wr(uint32_t a, uint32_t v) {
    if (a >= 0x1000) {
        int i = a == 0x2000;
        NEED((a == 0x1000 || i) && in_have[i] < (in_left[i] < (i ? 512u : 64u) ? in_left[i] : (i ? 512u : 64u)));
        memcpy(in_data[i] + in_have[i], &v, 4), in_have[i] += 4;
        return;
    }
    NEED(cru[0x128 / 4] >> 7 == 0 && !(cru[0x120 / 4] & 0xa0) && a < 0x1000);
    if (a == 0x10) v = 1u << 31;
    if (a == 0x14) usb_flags &= ~v;
    if ((a == 0x908 || a == 0x928 || a == 0xb08 || a == 0xb48)) v = usb[a / 4] & ~v;
    if (a == 0x900 || a == 0x920) {
        int i = a == 0x920;
        if (v >> 30 & 1) v &= ~(3u << 30), in_left[i] = in_have[i] = 0;
        if (v >> 31 && !EN(a)) {
            in_left[i] = usb[a / 4 + 4] & 0x7ffff, in_have[i] = 0;
            uint32_t size = i ? 512 : 64, want = in_left[i] ? (in_left[i] + size - 1) / size : 1;
            NEED((usb[a / 4 + 4] >> 19 & 1023) == want && v >> 26 & 1);
        }
    }
    if (a == 0x804 && !(v & 2) && !usb_there) NEED(usb[0xc / 4] >> 30 & 1 && !(grf[0x17c / 4] & 1)), usb_there = 1;
    usb[a / 4] = v;
}

static uint32_t usb_rd(uint32_t a) {
    if (a == 0x1000) {
        NEED(rx_at < rx_words && !rx_waiting);
        return rx_data[rx_at++];
    }
    NEED(a < 0x1000);
    if (a == 0x14) return pc_poll(), usb_flags | (uint32_t)rx_waiting << 4;
    if (a == 0x20) {
        NEED(rx_waiting);
        rx_waiting = 0;
        return rx_status;
    }
    if (a == 0x918) return 32 - in_have[0] / 4;
    if (a == 0x938) return EN(0x920) && in_have[1] >= (in_left[1] < 512 ? in_left[1] : 512) ? 0 : 128 - in_have[1] / 4;
    return usb[a / 4];
}

// ---- the Wi-Fi chip and its controller: with TEST 10 and 12 it works, with 11 nothing answers

#include "../core/crypto.h"
extern const uint8_t wifi_fw[];
enum { SDC = 0x10218000, PIN_ON = 1 << 8, PIN_CALLS = 1 << 17 };
static uint32_t sdc[0x90 / 4], sd_event, gpio1[2];
static uint8_t bus_byte[0x220], chip_byte[128], program[48056], post[8][800], heard_w[17000];
static uint32_t post_len[8], xfer_at, xfer_n, xfer_i;
static int post_in, post_out, sd_step, sd_write, chip_state, calling, rang, polls;
static uint64_t powered;

static void post_add(uint32_t id, const void *p, uint32_t n) {
    uint8_t *b = post[post_in % 8];
    uint32_t h[7] = {0, 0, 0xffff, 0, id, 28 + n, 0};
    memset(b, 0, 800);
    memcpy(b, h, 28);
    memcpy(b + 28, p, n);
    post_len[post_in++ % 8] = 28 + n;
    if (post_in - post_out == 1) calling = rang = 1;
}

// ---- a router with a password: TEST 10 knows it, 12 does not. It checks all we send, sends us
// away once, changes the group's key once, and answers when asked for an address.

static const uint8_t AP[6] = {0, 0, 0, 0, 0, 2}, ap_rsn[] = {48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0};
static uint8_t ap_pmk[32], ap_ptk[48], ap_gtk[16], us_at[6], set_pair[16], set_group[16];
static uint32_t ap_bits, ap_channel, ap_count, ap_visits, ap_pn, ap_m1, frame_due;

static void air(const uint8_t *f, uint32_t n) { // the chip hands us a frame
    static uint8_t b[700];
    memset(b, 0, 68);
    b[33] = (uint8_t)-40, b[49] = 6;
    memcpy(b + 28, f, 0);
    uint8_t *q = post[post_in % 8];
    uint32_t h[7] = {0, 0, 0xffff, n, 0, 68, 0};
    memset(q, 0, 800);
    memcpy(q, b, 68), memcpy(q, h, 28), memcpy(q + 68, f, n);
    post_len[post_in++ % 8] = 68 + n;
    if (post_in - post_out == 1) calling = rang = 1;
}

static uint8_t af[600];
static uint8_t *ap_begin(int kind, int flags) {
    memset(af, 0, sizeof af);
    af[0] = (uint8_t)kind, af[1] = (uint8_t)flags;
    memcpy(af + 4, us_at, 6), memcpy(af + 10, AP, 6), memcpy(af + 16, AP, 6);
    return af + 24;
}

static void ap_sign(uint8_t *e, uint32_t n, uint8_t *mic) {
    Hmac h;
    uint8_t d[20];
    memset(e + 81, 0, 16);
    hmac_key(&h, ap_ptk, 16);
    hmac_sha1(&h, e, n, d);
    memcpy(mic, d, 16);
}

static void ap_keys(uint32_t info, int with_group) { // one message about keys
    static const uint8_t snap[8] = {0xaa, 0xaa, 3, 0, 0, 0, 0x88, 0x8e};
    int locked = !(info & 8);
    uint8_t *p = ap_begin(8, locked ? 0x42 : 2), list[64] = {0}, mic[16];
    if (locked) p += 8;
    memcpy(p, snap, 8);
    uint8_t *e = p + 8;
    uint32_t n = 0;
    e[0] = 2, e[1] = 3, e[4] = 2, e[5] = (uint8_t)(info >> 8), e[6] = (uint8_t)info, e[8] = 16, e[16] = (uint8_t)++ap_count;
    if (info & 8) for (int i = 0; i < 32; i++) e[17 + i] = (uint8_t)(i * 7 + ap_visits);
    if (with_group) {
        if (info & 8) memcpy(list, ap_rsn, 22), n = 22;
        list[n] = 0xdd, list[n + 1] = 22, list[n + 3] = 0x0f, list[n + 4] = 0xac, list[n + 5] = 1, list[n + 6] = locked ? 2 : 1;
        for (int i = 0; i < 16; i++) list[n + 8 + i] = ap_gtk[i] = (uint8_t)(0x90 + i * 3 + ap_count);
        n += 24;
        if (n & 7) list[n] = 0xdd, n = (n + 7) & ~7u;
        aes_wrap(ap_ptk + 16, list, n, e + 99);
        n += 8;
        e[98] = (uint8_t)n;
    }
    e[3] = (uint8_t)(95 + n);
    if (info & 0x100) ap_sign(e, 99 + n, mic), memcpy(e + 81, mic, 16);
    air(af, (uint32_t)(e - af) + 99 + n + (locked ? 8 : 0));
}

static void ap_hears(const uint8_t *f, uint32_t n, int locked) {
    NEED(ap_channel == 6 && ap_bits >> 9 & 1 && equal(f + 4, AP, 6) && f[22] | f[23]);
    int kind = f[0];
    if (kind == 0xb0) {
        memcpy(us_at, f + 10, 6);
        NEED(!locked && (us_at[0] & 3) == 2 && n == 30 && f[26] == 1);
        ap_begin(0xb0, 0)[2] = 2;
        ap_bits &= 1 << 9;
        memset(set_pair, 0, 16), memset(set_group, 0, 16);
        return air(af, 30);
    }
    NEED(equal(f + 10, us_at, 6));
    if (kind == 0) {
        NEED(f[24] == 0x11 && f[28] == 0 && f[29] == 5 && equal(f + 30, "first", 5) && equal(f + n - 22, ap_rsn, 22));
        ap_begin(0x10, 0)[4] = 1, af[29] = 0xc0;
        air(af, 30);
        ap_visits++, ap_m1 = 1;
        return ap_keys(0x8a, 0);
    }
    if (kind == 0xc0) return klog("MODEL: it says goodbye");
    if (kind == 0x48) return;
    NEED(kind == 8 && (f[1] & 0xbf) == 1 && !!(f[1] & 0x40) == locked);
    const uint8_t *p = f + 24;
    if (locked) {
        uint32_t pn = p[0] | p[1] << 8 | p[4] << 16;
        NEED(equal(set_pair, ap_ptk + 32, 16) && p[3] == 0x20 && pn == ++ap_pn);
        p += 8;
    }
    n -= (uint32_t)(p - f);
    NEED(p[0] == 0xaa && p[2] == 3);
    if (p[6] == 8) {
        NEED(locked && equal(set_group, ap_gtk, 16) && ap_bits >> 14 & 1);
        uint8_t *q = ap_begin(8, 0x42) + 8;
        memcpy(q, p, n);
        if (p[7] == 6) { // who is the router?
            const uint8_t *a = p + 8;
            NEED(n == 36 && a[7] == 1 && equal(a + 24, "\012\0\0\1", 4) && equal(a + 14, "\012\0\0\115", 4));
            q += 8;
            q[7] = 2, memcpy(q + 18, a + 8, 10), memcpy(q + 8, AP, 6), memcpy(q + 14, a + 24, 4);
            klog("MODEL: our router told where it is");
            return air(af, 32 + n + 8);
        }
        static const uint8_t options[] = {1, 4, 255, 255, 255, 0, 3, 4, 10, 0, 0, 1, 6, 4, 10, 0, 0, 1, 51, 4, 0, 1, 0, 0, 54, 4, 10, 0, 0, 1, 255};
        uint8_t *u = q + 8 + 20, *b = u + 8;
        if (u[3] == 53) return; // it knows no names
        NEED(u[3] == 67 && n == 8 + 28 + 300 && (b[242] == 1 || b[242] == 3));
        memset(af + 4, 255, 6);
        u[1] = 67, u[3] = 68, u[6] = u[7] = 0, b[0] = 2;
        b[16] = 10, b[19] = 77, b[242] = b[242] == 1 ? 2 : 5;
        memcpy(b + 243, options, sizeof options);
        return air(af, 32 + n + 8);
    }
    uint8_t e[200], mic[16], was[16];
    NEED(p[7] == 0x8e && n - 8 <= sizeof e);
    memcpy(e, p + 8, n - 8);
    n -= 8;
    uint32_t info = (uint32_t)e[5] << 8 | e[6];
    NEED(e[16] == ap_count && n == 4u + e[3]);
    if (info == 0x10a) {
        uint8_t d[76];
        memcpy(d, AP, 6), memcpy(d + 6, us_at, 6); // ours starts with 02 or more, so AP comes first
        uint8_t nonce[32];
        for (int i = 0; i < 32; i++) nonce[i] = (uint8_t)(i * 7 + ap_visits);
        int first = nonce[0] < e[17] || (nonce[0] == e[17] && nonce[1] < e[18]);
        memcpy(d + 12, first ? nonce : e + 17, 32), memcpy(d + 44, first ? e + 17 : nonce, 32);
        prf(ap_pmk, 32, "Pairwise key expansion", d, 76, ap_ptk, 48);
    }
    memcpy(was, e + 81, 16);
    ap_sign(e, n, mic);
    if (!equal(was, mic, 16)) {
        NEED(TEST == 12 && info == 0x10a);
        if (++ap_m1 <= 3) return ap_keys(0x8a, 0);
        ap_begin(0xc0, 0)[0] = 15;
        return air(af, 26);
    }
    if (info == 0x10a) NEED(equal(e + 99, ap_rsn, 22)), ap_keys(0x13ca, 1);
    else if (info == 0x30a) NEED(!locked && !(set_pair[0] | set_pair[1])), ap_pn = 0;
    else {
        NEED(info == 0x302 && locked);
        klog("MODEL: our router got its answer about the new key");
        if (ap_visits == 1) {
            ap_begin(0xc0, 0)[0] = 7;
            air(af, 26);
        }
    }
}

static void ap_config(const uint8_t *b, uint32_t id) {
    if (id == 24) {
        uint32_t bits = *(const uint32_t *)b;
        NEED(bits && !(bits & (bits - 1)) && equal(b + 45, us_at, us_at[0] ? 6 : 0));
        if (bits == 1 << 9) NEED(equal(b + 51, AP, 6));
        if (bits == 1 << 14 && b[58]) ap_bits &= ~bits;
        else ap_bits |= bits;
        if (bits == 1 << 5) NEED(b[16] == 1 && !b[17]);
    } else if (id == 23) ap_channel = b[4];
    else if (id == 4) {
        uint8_t *k = b[8] ? set_group : set_pair;
        NEED(b[12] == 3 && b[20] == 16 && equal(b + 28, AP, 6));
        if (b[4]) return (void)memset(k, 0, 16);
        NEED(equal(b + 34, b[8] ? ap_gtk : ap_ptk + 32, 16));
        memcpy(k, b + 34, 16);
        if (b[8] && b[16] == 1 && ap_visits == 1) frame_due = 1; // a new key for the group follows once we are on
    }
}

static uint32_t beacon(uint8_t *b, const char *name, int last, int channel) { // as the chip hands over what it hears
    uint32_t n = strlen(name), h[7] = {0, 0, 0, 38 + n + 9 + 22, 0, 68, 0};
    memset(b, 0, 68 + 38 + n + 9 + 22);
    memcpy(b, h, 28);
    b[33] = (uint8_t)-55;
    uint8_t *f = b + 68;
    f[0] = 0x80, f[21] = (uint8_t)last, f[34] = 0x10, f[37] = (uint8_t)n;
    memcpy(f + 38, name, n);
    f[38 + n] = 3, f[39 + n] = 1, f[40 + n] = (uint8_t)channel;
    static const uint8_t rates[6] = {1, 4, 0x82, 0x84, 0x8b, 0x96};
    memcpy(f + 41 + n, rates, 6), memcpy(f + 47 + n, ap_rsn, 22);
    f[32] = 100;
    return 68 + 38 + n + 9 + 22;
}

static void heard_all(void) { // a whole transfer has arrived
    if (xfer_at == 0x10000) {
        NEED(chip_state == 0 && *(uint32_t *)heard_w == 0x5a5a5a5a);
        for (int i = 0; i < 48056; i++) NEED(program[i] == wifi_fw[i]);
        chip_state = 2;
    } else if (chip_state == 0) {
        NEED(xfer_at + xfer_n <= sizeof program);
        memcpy(program + xfer_at, heard_w, xfer_n);
    } else if (chip_state == 2) {
        static uint32_t have;
        NEED(chip_byte[18] + chip_byte[19] * 256 == 16716 && xfer_at == have);
        for (uint32_t i = 0; i < xfer_n; i++) NEED(heard_w[i] == wifi_fw[48056 + xfer_at + i]);
        if ((have += xfer_n) == 16716) chip_state = 5;
    } else {
        uint32_t id = *(uint32_t *)(heard_w + 16), n = *(uint32_t *)(heard_w + 20);
        static uint32_t have, frame_n, frame_locked;
        if (frame_n) { // the frame that belongs to the message before
            memcpy(heard_w + 1000 + xfer_at, heard_w, xfer_n);
            if (xfer_at + xfer_n < frame_n) return;
            uint32_t n = frame_n;
            uint8_t done[52] = {0};
            frame_n = 0;
            done[1] = heard_w[1000] == 0x48 && ap_visits == 2; // the second time it falls silent. No beacons either: the real chip keeps them
            post_add(1, done, 52);
            return ap_hears(heard_w + 1000, n, (int)frame_locked);
        }
        memcpy(heard_w + 1000 + xfer_at, heard_w, xfer_n);
        if (xfer_at == 0) have = 0;
        else id = *(uint32_t *)(heard_w + 1016), n = *(uint32_t *)(heard_w + 1020);
        if ((have += xfer_n) < n) return;
        NEED(chip_byte[18] == 0 && chip_byte[17] && have == ((n + 3) & ~3u));
        if (id == 0) {
            NEED(n == 554 && heard_w[1000 + 28] == 0x50);
            post_add(8, "9_9_9\0model", 30);
            return;
        }
        const uint8_t *m = heard_w + 1028;
        if (id == 7) {
            NEED(n == 517 && m[1] == 3 && m[6] == 1 && m[83] == 1 && m[96] == 2 && m[112] == (m[111] ? 32 : 24));
            frame_n = m[10] | (uint32_t)m[11] << 8, frame_locked = m[111];
            return;
        }
        ap_config(m, id);
        post_add(17, "", 0);
        if (id == 23) post_add(18, "", 0);
        if (id != 1) return;
        NEED(n == 28 + 16 + 150 + 36 + 8 + 16);
        uint8_t *b = post[post_in % 8]; // one frame that says how long the next message is, then two in one
        uint32_t next = 64 + 160 + 160;
        uint32_t one = beacon(b, "alone", 1, 1);
        *(uint32_t *)(b + 20) |= next << 16;
        post_len[post_in++ % 8] = one;
        b = post[post_in % 8];
        memset(b, 0, 800);
        uint32_t h[8] = {0x3412ccff, 0, 0, 0, 30, 64, 0, 2};
        memcpy(b, h, 32);
        *(uint16_t *)(b + 32) = *(uint16_t *)(b + 34) = 160;
        beacon(b + 64, "first", 2, 6), beacon(b + 224, "second", 3, 11);
        post_len[post_in++ % 8] = next;
        post_add(5, "", 0);
    }
}

static int chip_there(void) { return powered && now_us() - powered > 200000 && (TEST == 10 || TEST == 12); }

static uint32_t bus_talk(uint32_t arg) { // one byte
    int fn = arg >> 28 & 7, out = arg >> 31;
    uint32_t a = arg >> 9 & 0x1ffff;
    NEED(sd_step == 4 && fn < 2 && a < (fn ? sizeof chip_byte : sizeof bus_byte));
    uint8_t *b = fn ? &chip_byte[a] : &bus_byte[a];
    if (fn) NEED(bus_byte[2] == 2);
    if (out) *b = (uint8_t)arg;
    if (!fn && a == 2) bus_byte[3] = bus_byte[2];
    if (fn && out && a == 32 && arg & 2) calling = 0;
    if (fn && out && a == 17 && (arg & 255) == 1 && post_in > post_out) {
        NEED(!calling);
        if (++post_out < post_in) calling = rang = 1;
    }
    if (fn && !out && a == 64) *b = (uint8_t)chip_state;
    if (fn && !out && a == 35) *b = 0;
    if (fn && !out && a == 2) *b = (uint8_t)(post_in > post_out ? post_len[post_out % 8] : 0);
    if (fn && !out && a == 3) *b = (uint8_t)(post_in > post_out ? post_len[post_out % 8] >> 8 : 0);
    return *b;
}

static void sdc_wr(uint32_t a, uint32_t v) {
    NEED(!(cru[0xe4 / 4] >> 11 & 1) && !(cru[0xd8 / 4] >> 13 & 1) && !(cru[0x124 / 4] >> 2 & 1));
    if (a == 0x200) {
        NEED(sd_write && xfer_i < xfer_n);
        memcpy(heard_w + xfer_i, &v, 4);
        if ((xfer_i += 4) == xfer_n) sd_event |= 8, sd_write = 0, heard_all();
        return;
    }
    NEED(a < 0x90);
    if (a == 0x44) sd_event &= ~v;
    else if (a == 0) sdc[0] = v & ~7u;
    else if (a != 0x2c) sdc[a / 4] = v;
    else if (v != 0x80202000) {
        uint32_t arg = sdc[0x28 / 4], n = v & 63, *said = &sdc[0x30 / 4];
        NEED(v >> 29 == 5 && !sd_event && sdc[4] & 1 && sdc[1] & 1);
        NEED((grf[0xb8 / 4] & 0xf3f) == 0xa2a && (grf[0xa8 / 4] & 0xc0) == 0x80 && (sdc[2] || sd_step == 4));
        sd_event = 4;
        if (n == 0) NEED(v >> 15 & 1), sd_step = 1;
        else if (!chip_there()) sd_event = 0x104;
        else if (n == 5) NEED(sd_step >= 1), sd_step = 2, *said = 0x20ff8000u | (arg && ++polls > 3 ? 1u << 31 : 0);
        else if (n == 3) NEED(sd_step == 2 && polls > 3), sd_step = 3, *said = 0x10000;
        else if (n == 7) NEED(sd_step == 3 && arg == 0x10000), sd_step = 4, *said = 0x700;
        else if (n == 52) *said = 0x1000 | bus_talk(arg);
        else {
            NEED(n == 53 && sd_step == 4 && bus_byte[0x111] == 2 && (bus_byte[7] & 3) == 2 && sdc[6] == 1);
            uint32_t count = arg & 511, size = arg >> 27 & 1 ? count * 512 : count ? count : 512;
            NEED(sdc[0x20 / 4] == size && !(size & 3) && xfer_i == xfer_n && (v >> 10 & 1) == arg >> 31);
            xfer_at = arg >> 9 & 0x1ffff, xfer_n = size, xfer_i = 0, sd_write = arg >> 31;
            *said = 0x1000;
        }
    }
}

static void ap_clock(void) {
    static uint64_t next, change;
    if (now_us() < next || post_in - post_out > 2 || !(ap_bits >> 14 & 1)) return;
    next = now_us() + 100000;
    if (frame_due == 1 && ap_visits == 1 && set_group[0]) frame_due = 2, change = now_us() + 1000000;
    if (frame_due == 2 && now_us() > change) frame_due = 3, ap_keys(0x1382, 1);
}

static uint32_t sdc_rd(uint32_t a) {
    uint32_t left = sd_write ? 0 : (xfer_n - xfer_i) / 4;
    if (a == 0x200) {
        NEED(left);
        uint32_t v = 0;
        if (chip_state == 0) memcpy(&v, program + xfer_at + xfer_i, 4);
        else {
            const uint8_t *b = post[post_out % 8];
            NEED(post_in > post_out && xfer_at + xfer_i < 800);
            memcpy(&v, b + xfer_at + xfer_i, 4);
            if (xfer_i + 4 == xfer_n && b[22] | b[23] && b[16] == 0) post_out++; // the next follows unasked
        }
        if ((xfer_i += 4) == xfer_n) sd_event |= 8;
        return v;
    }
    if (a == 0x44) return sd_event;
    if (a == 0x48) return (left > 256 ? 256 : left) << 17;
    return a < 0x90 ? sdc[a / 4] : 0;
}

// ---- everything else

enum { FRAME_US = 29480 };
static uint32_t *find(uint32_t a, uint32_t *masked) {
    *masked = 0;
    if (a >= CRU && a < CRU + 0x200) return *masked = 1, &cru[(a - CRU) / 4];
    if (a >= GRF && a < GRF + 0x300) return *masked = 1, &grf[(a - GRF) / 4];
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
    if (a >= SDC && a < SDC + 0x400) return sdc_wr(a - SDC, v);
    if (a >> 16 == 0x1018) return usb_wr(a & 0xffff, v);
    if (a >= GPIO2 + 0x30 && a < GPIO2 + 0x50) { // the pin remembers that it was called
        if (a == GPIO2 + 0x4c && v & PIN_CALLS) rang = 0;
        return;
    }
    if (a == 0x20080000 || a == 0x20080004) {
        NEED(!(cru[0xf0 / 4] >> 10 & 1) && !(grf[0xbc / 4] & 3));
        gpio1[(a & 4) / 4] = v;
        if (!(gpio1[0] & gpio1[1] & PIN_ON)) powered = 0, sd_step = chip_state = 0;
        else if (!powered) powered = now_us();
        return;
    }
    uint32_t *p = find(a, &masked);
    if (a >= GPIO2 && a < GPIO2 + 0x100) NEED(!(cru[0xf0 / 4] >> 11 & 1));
    if (a == CRU + 0x104) {
        NEED(v == 0xeca8 && pmu[0x38 / 4] == (TEST == 9 ? 0x5242c303 : 0x5242c300));
        klog("MODEL: restart into %s", TEST == 9 ? "our kernel" : "the working OS");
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
    static int late;
    if (!late && now_us() > 50000000) late = 1, klog("MODEL line %d: still busy after 50 s, last with %x", __LINE__, a), stop(); // a hang tells where
    if (a >= I2C && a < I2C + 0x400) return i2c_rd(a - I2C);
    if (a >= MMC && a < MMC + 0x400) return mmc_rd(a - MMC);
    if (a >= SDC && a < SDC + 0x400) return sdc_rd(a - SDC);
    if (a >> 16 == 0x1018) return usb_rd(a & 0xffff);
    if (a >= GPIO2 + 0x30 && a < GPIO2 + 0x50) return a == GPIO2 + 0x44 && rang ? PIN_CALLS : 0;
    if (a == 0x20080000 || a == 0x20080004) return gpio1[(a & 4) / 4];
    if (a == WDT + 8) return 0u - (uint32_t)now_us();
    if (a >= WDT && a < WDT + 0x20) return 0;
    if (a == GPIO2 + 0x50) {
        play();
        int ready = at >= 0 && script[at].x >= 0 && now_us() / 1000 % 10 < 2; // one pulse per reading
    if (TEST == 10) ap_clock();
        return 1u << 14 | (uint32_t)ready << 19 | (calling ? PIN_CALLS : 0);
    }
    if (a == VOP + 0x10) return vop[4] | (now_us() / FRAME_US > vop_clear ? 2 : 0) | 4;
    return *find(a, &masked);
}

void model_start(void) {
    cru[0xec / 4] = cru[0xf0 / 4] = 0xffff; // every clock off, translation on, light off: the worst case
    cru[0xd8 / 4] = cru[0xe4 / 4] = 0xffff;
    Pass pw;
    pass_begin(&pw, "a test password", "first");
    while (TEST >= 10 && !pass_step(&pw, 100)) {}
    memcpy(ap_pmk, pw.out, 32);
    sdc[0x6c / 4] = 0x5342270a;
    static const uint8_t facts[6] = {0x20, 4, 0x96, 0x02, 0x48, 0x53};
    bus_byte[9 + 1] = 2; // where the facts are: 0x200
    memcpy(bus_byte + 0x200, facts, 6);
    cru[0] = 0x304b, cru[1] = 0x1441, cru[0x40 / 4] = 0x1111, cru[0x44 / 4] = 0x2300, cru[0x48 / 4] = 0x1113;
    pwm[5] = 0x4d5, pwm[6] = 0x36e, pwm[7] = TEST == 8 ? 0 : 0xb;
    mmc[0] = 0x30, mmc[0x6c / 4] = 0x5342270a, mmc[0x18 / 4] = 0x10000, mmc[0x24 / 4] = 0x280c;
    int open[3] = {(int)"disk.raw", 1, 8}, f = host(1, open);
    int read[3] = {f, (int)disk, IN_FILE * 512};
    if (f >= 0 && *disk_read != 1) host(6, read);
    if (f >= 0) host(2, &f);
    *disk_read = 1;
#if TEST == 13
    uint32_t *fetched = (uint32_t *)MODEL_SYSTEM; // this very kernel, as if it came from GitHub
    memcpy(fetched, _start, ((uint32_t *)_start)[11]);
    fetched[fetched[11] / 4] = crc32(fetched, fetched[11]);
#endif
    if (TEST == 8) memcpy(disk + 2048 * 512, "FROSLOG!\0\0\0\0\5", 13);
    if (TEST == 6) disk[5 * 32 * 512 + 100] = 7;
    usb[0x40 / 4] = 0x4f54310a, usb[0x44 / 4] = 0x24, usb[0x48 / 4] = 2 << 10, usb[0x4c / 4] = 0x3cc0000, usb[0x50 / 4] = 1 << 25 | 1 << 14;
    vop[0x304 / 4] = 1;
    vop[0] = 0x3a;
    grf[0xcc / 4] = grf[0xd0 / 4] = 0x5555;
}
#endif
