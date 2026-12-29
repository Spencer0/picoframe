// What the parts of the kernel share.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "board.h"

#define dsb() __asm__ volatile("dsb" ::: "memory")
#define isb() __asm__ volatile("isb" ::: "memory")

void *memcpy(void *restrict, const void *restrict, size_t);
void *memset(void *, int, size_t);
size_t strlen(const char *);

uint64_t now_us(void);
void wait_us(uint32_t us);
void klog(const char *f, ...); // %s, %d, %u, %x (always 8 digits), %c

// The emulator can be built to misbehave: 1 no touch chip, 2 it stops once, 3 a crash,
// 5 no storage chip, 6 someone else's data in our area, 7 the power goes during a save,
// 8 the PC asked for a test run, 9 a PC on the USB cable, 10 Wi-Fi, 11 Wi-Fi without its chip,
// 12 Wi-Fi with the wrong password, 13 keeping a system that was fetched.
#ifndef TEST
#define TEST 0
#endif

// The chip's registers. With -DVIRT, model.c plays the part of the chip.
#ifdef VIRT
uint32_t rd(uint32_t a);
void wr(uint32_t a, uint32_t v);
void model_start(void);
#else
static inline uint32_t rd(uint32_t a) { return *(volatile uint32_t *)a; }
static inline void wr(uint32_t a, uint32_t v) { *(volatile uint32_t *)a = v; }
#endif

// frame.c: the frame's devices
enum { CRU = 0x20000000, GRF = 0x20008000, PMU = 0x100a0000, WDT = 0x2004c000, PWM = 0x20050000, TIMER5 = 0x200440a0,
       VOP = 0x1010e000, GPIO2 = 0x20084000, I2C = 0x20072000 };

void aim(int ours); // what starts if we crash or hang: our kernel in the main slot, or Linux in the spare
void speed_up(void);
__attribute__((noreturn)) void restart(int ours); // into Linux, or into our kernel again
void watchdog_start(void);
void watchdog_kick(void);
int watchdog_runs(void);
void pins_start(void);
void screen_start(uint32_t *picture);
int frame_signal(int forget); // 1 if a new frame has begun since the signal was last forgotten
int button(void);             // 0, 1 after a short press, 2 once held for a second and a half

enum { TOUCH_STARTING, TOUCH_OK, TOUCH_FAILED };
extern int touch_state;
void touch_poll(void);  // call as often as possible; reports through on_touch
int tilt_read(int *up); // 1 if it has a new reading: 1000 upright, -1000 upside down
void on_touch(int type, int x, int y, uint64_t t); // as if the frame stands upright; t: when we first knew
void bus_scan(void);
#ifdef VIRT
void arith_check(void);
#define MODEL_SYSTEM (LOAD_AT + LOAD_MAX) // for test 13: a system to fetch
#endif
void dump(const char *name, uint32_t base, int bytes);

// store.c: the storage chip, and plat_load and plat_save
void store_poll(void);   // call often; does a little at a time
void store_end(void);    // before a restart: finishes saving and keeps the log
void store_ready(void);  // in kernel.c: the saves have been read
void store_test(uint32_t seconds); // in kernel.c: go back to Linux after this long without a touch
// How this system was started: from the startup slot, sent by the PC, fetched, or kept from an earlier fetch.
enum { RUN_SLOT, RUN_TRIAL, RUN_NEW, RUN_KEPT };
void store_open(void);                                // reads the saves now, about 40 ms
void kept_begin(int how, int place, uint32_t crc);    // what the system before us said
void kept_start(uint32_t newer_than);                 // starts a kept system, if there is one from after that time
int store_quiet(void);                                // no longer busy keeping one
__attribute__((noreturn)) void run_kept(int place);   // in kernel.c: it is in memory now
void store_saving(void); // in kernel.c: they are about to be written
int log_length(void);

// wifi.c: the Wi-Fi chip. Off until someone asks for the report.
void wifi_poll(void);
void wifi_end(void);
const char *wifi_report(int again);
void store_loaded(void); // in join.c: the saves are there, so go back to the network we know

// usb.c: the cable to the PC, and plat_link and plat_send
void usb_poll(void); // call as often as possible
void usb_end(void);
void link_line(char *line);  // these three in kernel.c: a line from the bridge,
void tap(int x, int y);      // a press, as the viewer sees the screen,
void leave_soon(int where);  // and leaving once the answer is out:
enum { TO_LINUX, TO_OURS, TO_LOADED };
void fetch(const char *what); // in kernel.c: a page, to try the network
uint32_t crc32(const void *p, uint32_t n); // in store.c
