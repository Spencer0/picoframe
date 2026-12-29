// Drawing with a finger: colors, three widths, an eraser, and Clear, which asks for a second tap.
// The paper is kept while other apps are open, but not through a restart: it is far larger than a save.
#include "app.h"
#include "gfx.h"

enum { PANEL = 176, COLORS = 8, ERASER = COLORS, SIZES = 3, NEAR = 3 };
enum { CX = 14, CY = 144, CSTEP = 76, SX = 7, SY = 470, SSTEP = 54, BX = 12, BW = PANEL - 2 * BX, BH = 88, EY = 556, KY = 664 };
enum { NOTHING = -1, SIZE = 20, CLEAR = 30 }; // what is under a finger: a color, ERASER, SIZE + i or CLEAR
static const uint32_t colors[COLORS] = {0x15171c, 0x8a5630, 0xe5343d, 0xff8a1f, 0xffd21f, 0x2fae4e, 0x2468e8, 0x9340d0};
static const uint8_t widths[SIZES] = {6, 14, 34}, rubs[SIZES] = {24, 50, 100};

// The part of a picture right of the buttons, as gfx.h keeps it: columns go from right to left, so this is where it begins.
static uint32_t paper[(W - PANEL) * H];
static int ready, pen, size = 1, drawing, last_x, last_y, held = NOTHING;
static uint64_t sure_until; // Clear waits for the second tap
static int left = W, top = H, right, bottom; // what to show again

static void changed(int l, int t, int r, int b) {
    if (l < left) left = l;
    if (t < top) top = t;
    if (r > right) right = r;
    if (b > bottom) bottom = b;
}

static void wipe(void) {
    for (int i = 0; i < (W - PANEL) * H; i++) paper[i] = 0xffffff;
    changed(PANEL, 0, W, H);
}

// Straight onto the paper, as more touches may come before the next picture. One can also come between
// drawing a picture and copying it to the screen, so the limits of that one are put back.
static void ink(int x, int y) {
    int l = gfx_left, t = gfx_top, r = gfx_right, b = gfx_bottom;
    int wide = pen == ERASER ? rubs[size] : widths[size], m = wide / 2 + 2;
    uint32_t *was = gfx_px;
    gfx_px = paper;
    gfx_clip(PANEL, 0, W, H);
    gfx_line(last_x, last_y, x, y, wide, pen == ERASER ? 0xffffff : colors[pen], 255);
    gfx_px = was;
    gfx_clip(l, t, r, b);
    l = (x < last_x ? x : last_x) - m, r = (x > last_x ? x : last_x) + m;
    t = (y < last_y ? y : last_y) - m, b = (y > last_y ? y : last_y) + m;
    if (r > PANEL) changed(l < PANEL ? PANEL : l, t, r, b);
    last_x = x, last_y = y;
}

static int at(int x, int y) {
    if (x >= PANEL) return NOTHING;
    if (y >= CY && y < CY + COLORS / 2 * CSTEP) return (y - CY) / CSTEP * 2 + (x >= PANEL / 2);
    if (y >= SY - 8 && y < SY + SSTEP + 8) return SIZE + (x < SX + SSTEP ? 0 : x < SX + 2 * SSTEP ? 1 : 2);
    if (hits(x, y, 0, EY, PANEL, BH)) return ERASER;
    return hits(x, y, 0, KY, PANEL, BH) ? CLEAR : NOTHING;
}

static void open(uint64_t now) {
    (void)now;
    if (!ready) ready = 1, wipe();
    drawing = 0, held = NOTHING, sure_until = 0;
}

static void touch(int type, int x, int y, uint64_t now) {
    if (type == DOWN) {
        held = at(x, y);
        drawing = x >= PANEL;
        if (held != CLEAR && sure_until) sure_until = 0, changed(0, 0, PANEL, H);
        if (drawing) last_x = x, last_y = y, ink(x, y);
        if (held >= SIZE && held < SIZE + SIZES) size = held - SIZE;
        else if (held >= 0 && held <= ERASER) pen = held;
        if (held != NOTHING) changed(0, 0, PANEL, H);
    }
    if (type == MOVE && drawing) { // many tiny steps would make the edge of the line rough
        int dx = x - last_x, dy = y - last_y;
        if (dx * dx + dy * dy >= NEAR * NEAR) ink(x, y);
    }
    if (type != UP) return;
    if (held == CLEAR && at(x, y) == CLEAR) {
        if (now < sure_until) sure_until = 0, wipe();
        else sure_until = now + 3000000;
    }
    if (held != NOTHING) changed(0, 0, PANEL, H);
    drawing = 0, held = NOTHING;
}

static void button(int y, const char *name, uint32_t c, int a) {
    gfx_round(BX, y, BW, BH, 24, c, a);
    gfx_text(F_UI, PANEL / 2, y + BH / 2 + gfx_cap(F_UI) / 2, CENTER, name, 0xffffff, 255);
}

static void draw_panel(void) {
    gfx_gradient(0x4a5570, 0x343c52);
    draw_home_button(255, 0);
    for (int i = 0; i < COLORS; i++) {
        int x = CX + i % 2 * CSTEP, y = CY + i / 2 * CSTEP;
        if (i == pen) gfx_round(x, y, 72, 72, 36, 0xffffff, 255);
        gfx_round(x + 7, y + 7, 58, 58, 29, colors[i], 255);
    }
    for (int i = 0; i < SIZES; i++) {
        int x = SX + i * SSTEP, d = 8 + i * 10;
        gfx_round(x + 2, SY + 2, SSTEP - 4, SSTEP - 4, SSTEP / 2, 0xffffff, i == size ? 255 : 40);
        gfx_round(x + (SSTEP - d) / 2, SY + (SSTEP - d) / 2, d, d, d / 2, i == size ? 0x343c52 : 0xffffff, 255);
    }
    if (pen == ERASER) gfx_round(BX - 5, EY - 5, BW + 10, BH + 10, 29, 0xffffff, 255);
    button(EY, "Eraser", pen == ERASER ? 0x3d5afe : 0xffffff, pen == ERASER ? 255 : 40);
    button(KY, sure_until ? "Sure?" : "Clear", sure_until ? 0xe5343d : 0xffffff, sure_until ? 255 : held == CLEAR ? 90 : 40);
}

static int draw(uint64_t now, int force) {
    if (sure_until && now >= sure_until) sure_until = 0, changed(0, 0, PANEL, H);
    if (!force && left >= right) return 0;
    if (!force) gfx_clip(left, top, right, bottom);
    left = W, top = H, right = bottom = 0;
    int l = gfx_left, r = gfx_right;
    for (int x = l < PANEL ? PANEL : l; x < r; x++) {
        int from = (W - 1 - x) * H + gfx_top;
        __builtin_memcpy(gfx_px + from, paper + from, (gfx_bottom - gfx_top) * 4);
    }
    if (l < PANEL) {
        gfx_clip(l, gfx_top, r < PANEL ? r : PANEL, gfx_bottom);
        draw_panel();
        gfx_clip(l, gfx_top, r, gfx_bottom);
    }
    return 1;
}

const App draw_app = {open, touch, draw};
