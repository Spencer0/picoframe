// Between the Wi-Fi chip (wifi.c) and joining a network with it (join.c).
#pragma once
#include "hw.h"
#include "../core/plat.h"

typedef struct {
    uint8_t id[6], name[33], channel, kind, lowest, dtim; // lowest: the slowest rate everyone there must know, in 500 kbit/s
    uint8_t rsn[66];       // how it wants to be spoken to, as it says so itself
    uint16_t interval, abilities, basic;
    int signal, seen;
} Station;

// wifi.c. What is asked here happens in this order, one after the other.
enum { RADIO_OFF, RADIO_BUSY, RADIO_READY, RADIO_BROKEN };
int radio(void);                  // READY: running, and nothing left to do
void radio_look(int again);       // starts it if it is off; again: looks around even if it did before
const Station *radio_find(const char *name); // the strongest one with this name
void radio_tune(const Station *s);
void radio_joined(int number);    // the number the network gave us
void radio_left(void);
void radio_key(int group, int index, const uint8_t *key, int len); // 16 bytes for AES, 32 for the older TKIP
void radio_send(const uint8_t *frame, uint32_t len, int locked);   // a whole frame with its 24-byte header
int radio_room(void);             // 1 if a frame can wait its turn
extern uint8_t mac[6];

// join.c
void join_poll(void);
void join_heard(const uint8_t *frame, uint32_t len);
void join_sent(int ok);           // whether the network confirmed our frame
void join_lost(const char *why);
const char *join_state(void);     // 0 if there is nothing to say
int join_busy(void);              // 1 while looking around would get in the way
void join_report(char *out);      // for the PC, up to 400 characters
void stir(const void *p, uint32_t n); // anything hard to guess, for random numbers
