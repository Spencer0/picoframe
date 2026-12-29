// Storage: the frame's eMMC chip, and the saves on it. U-Boot has just read us from the chip,
// so it is awake, selected and running at full width; we only ask for single blocks.
// Commands and order follow U-Boot's own driver (0x6000e084 in the backup).
//
// Saves live in `radical_update`, 64 MB the maker left blank and nothing here uses:
//   sectors 0 to 2047      64 places of 32 sectors. Each save writes everything to the next
//                          place, so the one before survives if the power goes meanwhile.
//   sectors 2048 to 2304   the log of the last run, for loop/fr.ps1 kernel-log. The PC can put a
//                          number of seconds in its first sector, for a test run that ends itself.
#include "hw.h"
#include "../core/plat.h"

enum { MMC = 0x1021c000, CTRL = MMC, CLKENA = MMC + 0x10, CTYPE = MMC + 0x18, BLKSIZ = MMC + 0x1c, BYTCNT = MMC + 0x20,
       INTMASK = MMC + 0x24, CMDARG = MMC + 0x28, CMD = MMC + 0x2c, RESP0 = MMC + 0x30, EVENTS = MMC + 0x44, STATUS = MMC + 0x48,
       VERID = MMC + 0x6c, BMOD = MMC + 0x80, FIFO = MMC + 0x200 };
enum { DONE = 4, DATA_OVER = 8, ANY_ERROR = 0xbfc2, BUSY = 1 << 9 };
#define SEND 0xa0000000u // start, and hold the command line as this chip needs
#define FAILED_BITS 0xfdf80000u // in the card's answer

enum { AREA = 2711552, PLACES = 64, PLACE = 32, LOG_PLACE = PLACES * PLACE, LOG_SECTORS = 256, AREA_END = AREA + LOG_PLACE + 1 + LOG_SECTORS };
enum { MAGIC0 = 0x534f5246, SAVE1 = 0x45564153, LOG1 = 0x21474f4c }; // "FROS" "SAVE", "FROS" "LOG!"

typedef struct { uint32_t magic0, magic1, seq, len, crc; } Head;
typedef struct { char name[16]; int len; } Entry;
static struct { Entry e; uint8_t data[1024]; } saves[8];
static union { Head h; uint8_t b[PLACE * 512]; uint32_t w[PLACE * 128]; } rec;
static uint32_t block[128], seqs[PLACES];

enum { STARTING, READY, OFF };
static int state, may_write, scan, failures;
static uint32_t seq;
static int place;

// ---- single blocks -------------------------------------------------------

static int until(uint32_t reg, uint32_t bits, int set, uint32_t us) {
    for (uint64_t t = now_us() + us; !!(rd(reg) & bits) != set;)
        if (now_us() > t) return 0;
    return 1;
}

static void clean(void) { // empties the data buffer, with the chip's own data mover and interrupts off
    wr(CTRL, (rd(CTRL) & ~0x2000030u) | 2);
    until(CTRL, 2, 0, 1000);
    wr(BMOD, 0);
    wr(INTMASK, 0);
}

static int ask(uint32_t cmd, uint32_t sector) {
    if (!until(CMD, 1u << 31, 0, 10000) || !until(STATUS, BUSY, 0, 500000)) return 0;
    wr(EVENTS, 0xffffffff);
    wr(BLKSIZ, 512);
    wr(BYTCNT, 512);
    if (cmd & 0x400) for (int i = 0; i < 128; i++) wr(FIFO, block[i]);
    wr(CMDARG, sector);
    dsb();
    wr(CMD, SEND | cmd);
    return 1;
}

static int read_block(uint32_t sector) {
    for (int go = 0; go < 3; go++) {
        if (ask(0x2351, sector) && until(EVENTS, DATA_OVER | ANY_ERROR, 1, 200000) && !(rd(EVENTS) & ANY_ERROR) &&
            !(rd(RESP0) & FAILED_BITS) && (rd(STATUS) >> 17 & 0x1fff) == 128) {
            for (int i = 0; i < 128; i++) block[i] = rd(FIFO);
            return 1;
        }
        if (!go) klog("storage: read of %u failed, events %x answer %x status %x", sector, rd(EVENTS), rd(RESP0), rd(STATUS));
        clean();
    }
    return 0;
}

// Only ever inside our own area, and only once everything there has been checked.
static int write_begin(uint32_t sector) {
    if (!may_write || sector < AREA || sector >= AREA_END) return 0;
    if ((rd(STATUS) >> 17 & 0x1fff) != 0) clean();
    return ask(0x2758, sector);
}

static int write_state(void) { // 0 busy, 1 done, -1 failed
    uint32_t e = rd(EVENTS);
    if (e & ANY_ERROR || (e & DONE && rd(RESP0) & FAILED_BITS)) return -1;
    return e & DATA_OVER && !(rd(STATUS) & BUSY);
}

uint32_t crc32(const void *data, uint32_t n) {
    const uint8_t *p = data;
    uint32_t c = 0xffffffff;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
    }
    return ~c;
}

// ---- starting: a block at a time, so touch never waits ----------------------

static void off(const char *why) {
    klog("storage: %s. Saves last until the power goes", why);
    state = OFF;
    may_write = 0;
}

static int find(const char *name) {
    for (int i = 0; i < 8; i++) {
        int k = 0;
        while (name[k] && saves[i].e.name[k] == name[k]) k++;
        if (saves[i].e.len && !name[k] && !saves[i].e.name[k]) return i;
    }
    return -1;
}

static void put(const char *name, const void *data, int len) {
    int i = find(name), n = (int)strlen(name);
    if (n > 15 || len < 1 || len > 1024) return;
    for (int k = 0; i < 0 && k < 8; k++) if (!saves[k].e.len) i = k;
    if (i < 0) return;
    memset(saves[i].e.name, 0, 16);
    memcpy(saves[i].e.name, name, n);
    memcpy(saves[i].data, data, len);
    saves[i].e.len = len;
}

static int load_place(int p) {
    int sectors = 1;
    for (int s = 0; s < sectors; s++) {
        if (!read_block(AREA + p * PLACE + s)) return 0;
        memcpy(rec.b + s * 512, block, 512);
        if (!s) {
            if (rec.h.len > sizeof rec - sizeof(Head)) return 0;
            sectors = (int)(sizeof(Head) + rec.h.len + 511) / 512;
        }
    }
    if (crc32(rec.b + sizeof(Head), rec.h.len) != rec.h.crc) return 0;
    int n = 0;
    for (uint32_t at = sizeof(Head); at + sizeof(Entry) <= sizeof(Head) + rec.h.len; n++) {
        Entry e;
        memcpy(&e, rec.b + at, sizeof e);
        at += sizeof e;
        if (e.len < 1 || e.len > 1024 || at + e.len > sizeof(Head) + rec.h.len || e.name[15]) break;
        if (find(e.name) < 0) put(e.name, rec.b + at, e.len); // anything newer in memory wins
        at += (e.len + 3) & ~3;
    }
    klog("storage: %d saves from copy %u in place %d", n, rec.h.seq, p);
    return 1;
}

static int slot_there(uint32_t sector) { return read_block(sector) && block[0] == 0x52444e41 && block[1] == 0x2144494f; } // "ANDROID!"

static int blank(void) {
    for (int i = 0; i < 128; i++) if (block[i]) return 0;
    return 1;
}

static void start_step(void) {
    static uint64_t began;
    if (!scan) {
        began = now_us();
        wr(CRU + 0xd8, 1u << 30); // the chip's two clocks
        wr(CRU + 0xec, 1u << 16);
        dsb();
        dump("storage", MMC, 0xa0);
        if ((rd(VERID) & 0xffff) != 0x270a) return off("not the controller we know");
        if (!(rd(CLKENA) & 1)) {
            klog("storage: card clock was off");
            wr(CLKENA, 1);
            wr(CMD, 0x80202000);
            until(CMD, 1u << 31, 0, 10000);
        }
        clean();
    } else if (scan == 1) {
        // Both startup slots where we think they are: then so is everything else.
        if (!slot_there(90112) || !slot_there(114688)) return off("the startup slots are not where they should be");
    } else if (scan < 2 + PLACES) {
        int p = scan - 2;
        if (!read_block(AREA + p * PLACE)) return off("cannot read the saves");
        if (block[0] == MAGIC0 && block[1] == SAVE1) seqs[p] = block[2];
        else if (!blank()) return off("something else is in our area");
    } else {
        if (!read_block(AREA + LOG_PLACE)) return off("cannot read the saves");
        if (!(block[0] == MAGIC0 && block[1] == LOG1) && !blank()) return off("something else is in our area");
        uint32_t test_s = block[0] == MAGIC0 ? block[3] : 0;
        int best;
        do {
            best = -1;
            for (int p = 0; p < PLACES; p++) if (seqs[p] && (best < 0 || seqs[p] > seqs[best])) best = p;
            if (best < 0) break;
            if (seqs[best] > seq) seq = seqs[best], place = (best + 1) % PLACES;
            if (load_place(best)) break;
            klog("storage: copy %u is damaged, trying the one before", seqs[best]);
            seqs[best] = 0;
        } while (1);
        // Never over the copy just loaded, even if damaged ones came after it.
        if (best >= 0 && place == best) place = (best + 1) % PLACES;
        state = READY;
        may_write = 1;
        klog("storage: ready in %u us, next copy %u in place %d", (uint32_t)(now_us() - began), seq + 1, place);
        if (test_s) { // for this start only
            memset(block, 0, 512);
            block[0] = MAGIC0, block[1] = LOG1;
            if (write_begin(AREA + LOG_PLACE)) while (!write_state() && now_us() - began < 1000000) {}
            store_test(test_s);
        }
        store_ready();
#if TEST == 7
        for (int i = 0; i < 128; i++) block[i] = i * 0x01010101u;
        plat_save("filler", block, 1024 / 2);
        plat_save("filler2", block, 1024 / 2);
#endif
        return;
    }
    scan++;
}

// ---- saving --------------------------------------------------------------

enum { IDLE, WRITING, CHECKING };
static int doing, sector, sectors, begun;
static uint64_t changed_at, dirty_at, block_at;

int plat_load(const char *name, void *buf, int len) {
    while (state == STARTING) start_step(); // an app opened within a moment of the start
    int i = find(name);
    if (i < 0 || saves[i].e.len != len) return 0;
    memcpy(buf, saves[i].data, len);
    return 1;
}

void plat_save(const char *name, const void *buf, int len) {
    put(name, buf, len);
    changed_at = now_us();
    if (!dirty_at) dirty_at = changed_at;
}

static void begin(void) {
    store_saving();
    memset(&rec, 0, sizeof rec);
    uint32_t at = sizeof(Head);
    for (int i = 0; i < 8; i++) {
        int n = saves[i].e.len;
        if (!n) continue;
        memcpy(rec.b + at, &saves[i].e, sizeof(Entry));
        memcpy(rec.b + at + sizeof(Entry), saves[i].data, n);
        at += sizeof(Entry) + ((n + 3) & ~3);
    }
    rec.h = (Head){MAGIC0, SAVE1, ++seq, at - sizeof(Head), crc32(rec.b + sizeof(Head), at - sizeof(Head))};
    sectors = (int)(at + 511) / 512;
    dirty_at = 0;
    doing = WRITING, sector = begun = 0;
}

static void retry(const char *why) {
    klog("storage: %s in place %d, events %x answer %x status %x", why, place, rd(EVENTS), rd(RESP0), rd(STATUS));
    clean();
    place = (place + 1) % PLACES;
    doing = IDLE;
    dirty_at = changed_at = now_us();
    if (++failures == 5) off("too many failed saves");
}

static void save_step(void) {
    uint64_t t = now_us();
    if (doing == IDLE) {
        // Wait for a pause in the changes, but not for long.
        if (dirty_at && (t - changed_at > 300000 || t - dirty_at > 2000000)) begin();
    } else if (doing == WRITING) {
        if (!begun) {
            memcpy(block, rec.w + sector * 128, 512);
            if (!write_begin(AREA + place * PLACE + sector)) return retry("write refused");
            begun = 1, block_at = t;
            return;
        }
        int s = write_state();
        if (s < 0) return retry("write failed");
        if (!s && t - block_at > 1000000) return retry("write never ended");
        if (!s) return;
        begun = 0;
        if (++sector == sectors) doing = CHECKING, sector = 0;
    } else {
        if (!read_block(AREA + place * PLACE + sector)) return retry("read back failed");
        for (int i = 0; i < 128; i++) if (block[i] != rec.w[sector * 128 + i]) return retry("wrong data");
        if (++sector < sectors) return;
        klog("storage: saved copy %u in place %d, %d sectors", seq, place, sectors);
        place = (place + 1) % PLACES;
        doing = IDLE, failures = 0;
    }
}

void store_poll(void) {
    if (state == STARTING) start_step();
    else if (state == READY) save_step();
}

// Before a restart: finish saving, then keep the log where the PC can read it.
void store_end(void) {
    uint64_t t = now_us();
    while (state == STARTING && now_us() - t < 1000000) start_step();
    if (dirty_at) changed_at = 0;
    while (state == READY && (dirty_at || doing) && now_us() - t < 2000000) save_step();
    if (state != READY || doing) return;
    klog("storage: keeping this log");
    int n = log_length();
    if (n > LOG_SECTORS * 512) n = LOG_SECTORS * 512;
    for (int s = 0; s <= (n + 511) / 512; s++) {
        memset(block, 0, 512);
        if (s) memcpy(block, (const char *)(uintptr_t)LOG_AT + (s - 1) * 512, 512);
        else block[0] = MAGIC0, block[1] = LOG1, block[2] = (uint32_t)n;
        if (!write_begin(AREA + LOG_PLACE + s)) return;
        t = now_us();
        int e;
        while (!(e = write_state()) && now_us() - t < 500000) {}
        if (e != 1) return;
    }
}
