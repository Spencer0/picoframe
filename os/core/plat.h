// Everything the apps may ask of the machine underneath. One file per platform
// implements this: plat/linux.c on the frame, plat/host.c on the PC.
#pragma once
#include <stdint.h>

typedef struct { int year, mon, mday, wday, hour, min, sec, ms; } Clock; // mon and wday from 0

typedef struct {
    int cpu[5]; // percent busy: all cores, then each one; -1 if that core is off
    int mem_total, mem_used, self_mem; // KB
    int disk_total, disk_free;         // MB
    int mhz, uptime, self_cpu;         // self_cpu is percent of one core, times 10
} Stats;

void plat_stats(Stats *s); // CPU figures cover the time since the last call
int plat_link(void);       // 1 while the PC bridge is connected
int plat_send(const char *line); // one line to the bridge, without the newline
void plat_clock(Clock *c);

// Settings. The first two return 0 on a system that cannot do it.
enum { NET_LOCKED, NET_OPEN, NET_OTHER }; // needs a password, needs none, or a kind we cannot join
typedef struct { char name[33]; signed char signal; char kind; } Net; // signal in dBm, about -30 good to -90 bad
int plat_smooth(int on);            // 1 always waits for the screen, 0 shows touches at once; -1 only asks. Returns 1 + what is set
const char *plat_wifi(int look);    // what Wi-Fi is doing; 1 looks around unless it is in use, 2 always
int plat_nets(Net *out, int max);   // the networks nearby, strongest first, each name once
const char *plat_network(int *joined); // the network we use or try to, or ""
void plat_join(const char *name, const char *password); // password 0: an open network. No name: forget the one we have

// A connection over the internet. All of these return at once; ask again later.
enum { CALL_WAIT, CALL_OPEN, CALL_ENDED, CALL_FAILED }; // ended: they have said all, there may still be some to read
int plat_open(const char *name, int port); // its number, or -1
int plat_state(int call);
int plat_write(int call, const void *p, int n); // how much of it was taken
int plat_read(int call, void *p, int n);
void plat_close(int call);                      // always, also after it failed

uint32_t plat_utc(void);                        // seconds since 1970 in Greenwich, 0 if not known yet
void plat_zone(int ahead);                      // our clock is this many seconds ahead of Greenwich
void plat_random(void *out, int n);             // nobody can guess these

const char *plat_run(const void *system, int n); // start this version of ourselves. Returns only if it cannot: why
const char *plat_kept(void);                     // whether this version is still there after a restart, in words

void plat_log(const char *s);
int plat_load(const char *name, void *buf, int len); // 1 if exactly len bytes were read
void plat_save(const char *name, const void *buf, int len);
