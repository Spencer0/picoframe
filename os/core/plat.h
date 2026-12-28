// Everything the apps may ask of the machine underneath. One file per platform
// implements this: plat/linux.c on the frame, plat/host.c on the PC.
#pragma once
#include <stdint.h>

typedef struct { int year, mon, mday, wday, hour, min, sec, ms; } Clock; // mon and wday from 0

void plat_clock(Clock *c);
void plat_log(const char *s);
int plat_load(const char *name, void *buf, int len); // 1 if exactly len bytes were read
void plat_save(const char *name, const void *buf, int len);
