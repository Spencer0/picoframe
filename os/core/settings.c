// Settings: how touches reach the screen, and which Wi-Fi network to use.
#include "app.h"
#include "gfx.h"
#include "plat.h"

enum { MAX = 32, ROW_H = 68, LIST_Y = 376, LIST_H = H - LIST_Y - 28, SW_X = 1090, SW_Y = 166, LOOK_X = 980, LOOK_Y = 294 };
enum { NOTHING = -1, SWITCH = -2, LOOK = -3 };
static Net nets[MAX];
static int count, scroll, held = NOTHING, drag_y, drag_scroll, moved;
static int top = H, bottom; // the strip to draw again: a whole screen takes 36 ms, a row 5
static const char *state;
static char picked[33];
static uint64_t look_at;

static int same(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

static void redo(int from, int to) {
    if (from < top) top = from;
    if (to > bottom) bottom = to;
}

static void redo_at(int what) {
    int y = LIST_Y + what * ROW_H - scroll;
    if (what == SWITCH) redo(136, 252);
    else if (what == LOOK) redo(290, 362);
    else if (what >= 0) redo(y < LIST_Y ? LIST_Y : y, y + ROW_H);
}

static void open(uint64_t now) {
    if (!plat_load("network", picked, sizeof picked)) picked[0] = 0;
    held = NOTHING;
    scroll = moved = 0;
    state = plat_wifi(1);
    look_at = now + 300000;
}

static int most(void) { return count * ROW_H > LIST_H ? count * ROW_H - LIST_H : 0; }

static int at(int x, int y) {
    if (plat_smooth(-1) && hits(x, y, 40, 136, 1200, 116)) return SWITCH;
    if (state && hits(x, y, LOOK_X - 10, LOOK_Y - 10, 270, 84)) return LOOK;
    int i = (y - LIST_Y + scroll) / ROW_H;
    return hits(x, y, 40, LIST_Y, 1200, LIST_H) && i < count ? i : NOTHING;
}

static void touch(int type, int x, int y, uint64_t now) {
    if (type == DOWN) held = at(x, y), drag_y = y, drag_scroll = scroll, moved = 0, redo_at(held);
    if (type == MOVE && drag_y >= LIST_Y && (moved || y - drag_y > 16 || drag_y - y > 16)) {
        moved = 1, held = NOTHING;
        scroll = drag_scroll + drag_y - y;
        if (scroll > most()) scroll = most();
        if (scroll < 0) scroll = 0;
        redo(LIST_Y, H);
    }
    if (type != UP) return;
    if (held != NOTHING && held == at(x, y)) {
        if (held == SWITCH) plat_smooth(plat_smooth(-1) == 1);
        else if (held == LOOK) state = plat_wifi(1), look_at = now + 300000;
        else {
            for (int i = 0; i < count; i++) if (same(nets[i].name, picked)) redo_at(i);
            __builtin_memcpy(picked, nets[held].name, sizeof picked);
            plat_save("network", picked, sizeof picked);
        }
    }
    redo_at(held);
    held = NOTHING, moved = 0;
}

static void bars(int x, int y, int signal, uint32_t c) {
    for (int i = 0; i < 4; i++) gfx_round(x + i * 11, y - 8 - i * 8, 8, 8 + i * 8, 3, c, signal > -84 + i * 10 ? 255 : 60);
}

static void padlock(int x, int y) {
    gfx_round(x + 3, y - 30, 18, 24, 9, 0xb9bfe0, 255);
    gfx_round(x + 7, y - 26, 10, 20, 5, 0x1b2130, 255);
    gfx_round(x, y - 18, 24, 18, 5, 0xb9bfe0, 255);
}

static int draw(uint64_t now, int force) {
    if (now >= look_at && held == NOTHING && !moved) { // the list holds still under a finger
        static Net fresh[MAX];
        look_at = now + 300000;
        __builtin_memset(fresh, 0, sizeof fresh);
        const char *s = plat_wifi(0);
        int n = s ? plat_nets(fresh, MAX) : 0;
        if (s != state || n != count || __builtin_memcmp(fresh, nets, sizeof nets)) {
            __builtin_memcpy(nets, fresh, sizeof nets);
            state = s, count = n, redo(290, H);
            if (scroll > most()) scroll = most();
        }
    }
    if (force) top = 0, bottom = H;
    if (top >= bottom) return 0;
    if (!force) gfx_clip(0, top, W, bottom > H ? H : bottom);
    top = H, bottom = 0;
    gfx_gradient(0x161c2a, 0x0c1018);
    if (count) for (int i = scroll / ROW_H; i < count && i * ROW_H - scroll < LIST_H; i++) {
        int y = LIST_Y + i * ROW_H - scroll, mine = same(nets[i].name, picked);
        if (y + ROW_H <= gfx_top || y >= gfx_bottom) continue;
        gfx_round(40, y + 3, 1200, ROW_H - 6, 20, mine ? 0x3d5afe : 0xffffff, i == held ? 90 : mine ? 150 : 16);
        bars(70, y + 50, nets[i].signal, 0xffffff);
        gfx_text(F_UI, 140, y + 45, LEFT, nets[i].name, 0xffffff, 255);
        if (mine) gfx_text(F_UI, 1150, y + 45, RIGHT, "Picked", 0xffffff, 255);
        if (nets[i].open) gfx_text(F_UI, mine ? 1030 : 1206, y + 45, RIGHT, "Open", 0xf2b632, 255);
        else padlock(1182, y + 47);
    }
    // What scrolled out of the list goes under the rest.
    if (gfx_top < LIST_Y) {
        int end = gfx_bottom;
        gfx_clip(gfx_left, gfx_top, gfx_right, end < LIST_Y ? end : LIST_Y);
        gfx_gradient(0x161c2a, 0x0c1018);
        gfx_clip(gfx_left, gfx_top, gfx_right, end);
    }
    draw_home_button(255, 0);
    gfx_text(F_DATE, 150, 88, LEFT, "Settings", 0xffffff, 255);

    int smooth = plat_smooth(-1);
    gfx_round(40, 136, 1200, 116, 28, 0xffffff, held == SWITCH ? 40 : 20);
    gfx_text(F_UI, 74, 184, LEFT, "Smooth picture", 0xffffff, smooth ? 255 : 120);
    // The line in os/kernel/kernel.c that this switch changes.
    gfx_text(F_MONO, 74, 228, LEFT, smooth ? "if ((!answer || smooth) && !first) wait_frame(smooth);" : "Not on this system", 0xb9bfe0, 255);
    if (smooth) {
        gfx_round(SW_X, SW_Y, 116, 60, 30, smooth == 2 ? 0x3ddc97 : 0x5a6478, 255);
        gfx_round(SW_X + (smooth == 2 ? 60 : 4), SW_Y + 4, 52, 52, 26, 0xffffff, 255);
    }
    gfx_text(F_DATE, 50, 344, LEFT, "Wi-Fi", 0xffffff, 255);
    gfx_text(F_UI, 220, 342, LEFT, state ? state : "Not on this system", 0xb9bfe0, 255);
    if (state) {
        gfx_round(LOOK_X, LOOK_Y, 260, 64, 24, 0xffffff, held == LOOK ? 90 : 34);
        gfx_text(F_UI, LOOK_X + 130, LOOK_Y + 44, CENTER, "Look again", 0xffffff, 255);
    }
    int max = most();
    if (max) {
        int bar = LIST_H * LIST_H / (count * ROW_H);
        gfx_round(1254, LIST_Y + (LIST_H - bar) * scroll / max, 6, bar, 3, 0xffffff, 90);
    }
    return 1;
}

const App settings_app = {open, touch, draw};
