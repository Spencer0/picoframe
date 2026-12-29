// Addresses for the frame (RK3126), or for QEMU's "virt" machine with -DVIRT.
#pragma once
#ifdef VIRT
#define RAM_BASE 0x40000000
#define RAM_MB 1024
#define DEV_BASE 0x08000000
#define DEV_MB 256
#define LINK_AT 0x50000000
#define SCREEN 0x58000000
#define LOG_AT 0x5f100000
#else
#define RAM_BASE 0x60000000
#define RAM_MB 1024
#define DEV_BASE 0x10000000
#define DEV_MB 272 // 0x10000000 to 0x20ffffff
#define LINK_AT 0x70000000
#define SCREEN 0x78000000 // one picture of 4096000 bytes
#define LOG_AT 0x7f100000  // where the maker's Linux keeps the log it shows as /proc/last_kmsg
#endif
#define LOAD_AT (RAM_BASE + 0x20000000u) // a new kernel from the PC, before it is started
#define LOAD_MAX 0x1000000
#define SCREEN_MB 4
#define LOG_SIZE 0x80000
