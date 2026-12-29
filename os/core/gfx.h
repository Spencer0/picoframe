// Software drawing. Coordinates are landscape, 1280x800, origin top left as you
// look at the frame. Colours are 0xRRGGBB; alpha runs from 0 to 255.
#pragma once
#include <stdint.h>
#include "font_table.h"

enum { W = 1280, H = 800 };
enum { LEFT, CENTER, RIGHT };

extern uint32_t *gfx_px; // 800x1280 portrait memory, as the panel scans it
// Only what is inside this box is drawn or copied to the screen. Whole screen at each new frame.
extern int gfx_left, gfx_top, gfx_right, gfx_bottom;
void gfx_clip(int left, int top, int right, int bottom);

void gfx_gradient(uint32_t top, uint32_t bottom); // whole screen, dithered
void gfx_fill(int x, int y, int w, int h, uint32_t c, int a);
void gfx_round(int x, int y, int w, int h, int r, uint32_t c, int a);
void gfx_line(float x0, float y0, float x1, float y1, float width, uint32_t c, int a);
void gfx_copy(uint32_t *screen, int flipped); // copies what this frame drew, turned 180 degrees if flipped
void gfx_crescent(float cx, float cy, float r, uint32_t c, int a);
int gfx_text(int font, int x, int baseline, int align, const char *s, uint32_t c, int a);
int gfx_text_w(int font, const char *s);
int gfx_cap(int font); // height of a digit, for centring text vertically
uint32_t gfx_mix(uint32_t from, uint32_t to, int t); // t from 0 to 255
