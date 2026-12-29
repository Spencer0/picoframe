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
const char *plat_other(void); // another system the frame can restart into, or 0
void plat_leave(void);        // do that

// Settings. The first two return 0 on a system that cannot do it.
typedef struct { char name[33]; signed char signal; char open; } Net; // signal in dBm, about -30 good to -90 bad
int plat_smooth(int on);            // 1 always waits for the screen, 0 shows touches at once; -1 only asks. Returns 1 + what is set
const char *plat_wifi(int look);    // what Wi-Fi is doing; look starts another look around
int plat_nets(Net *out, int max);   // the networks nearby, strongest first, each name once
void plat_log(const char *s);
int plat_load(const char *name, void *buf, int len); // 1 if exactly len bytes were read
void plat_save(const char *name, const void *buf, int len);
