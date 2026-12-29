// The internet, between the radio (join.c) and the apps (plat_open and the rest in core/plat.h).
#pragma once
#include <stdint.h>

void net_up(const uint8_t *mac); // we are on a network
void net_down(void);
void net_poll(void);
void net_in(const uint8_t *from, int type, const uint8_t *p, uint32_t n); // type: 0x800 IP, 0x806 ARP
void net_report(char *out);      // for the PC, up to 200 characters

// What it needs from the others
int net_out(const uint8_t *to, int type, const uint8_t *p, uint32_t n); // up to 576 bytes; 0 if there is no room now
void random_bytes(void *out, uint32_t n);
void time_is(uint32_t utc); // seconds since 1970
uint64_t now_us(void);
void klog(const char *f, ...);
