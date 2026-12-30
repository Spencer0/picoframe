// What news.c collects and draws, for show.c.
#pragma once
#include <stdint.h>
#include "plat.h"

enum { TEXT = 150, FROM = 30, SAY = 260 };
enum { SHUT, SMALL, WIDE, ROUND, OPEN };                       // mouths
typedef struct { char text[TEXT], from[FROM], more[SAY]; } Story; // more: a sentence or two about it, or ""
typedef struct { char text[SAY], from[FROM]; int rank, lat, lon; } Jam; // rank below 1000: an incident. In thousandths of a degree

void news_fetch(uint64_t now);          // keeps all of it fresh, call it often
int news_quiet(void);                   // nothing of ours is being fetched
const Story *news_stories(int *count);  // the first of each feed, then the second of each
const Jam *news_jams(int *count);       // count -1: not known
const char *news_name(int who);
int news_who(const Clock *c);           // the anchor of this shift, -1 at night
int news_shape(char c);                 // of the mouth
int news_thousandths(const char *v);
int news_roll(uint64_t now);            // moves the ticker on. Another number when it has moved
void news_ticker(uint64_t now);
void news_logo(void);
void news_chair(float cx, float cy);
