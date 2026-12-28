#include "app.h"
#include "gfx.h"
#include "plat.h"

void date_text(const Clock *c, char *out);

static uint8_t h24;
static int last_sec;
static uint64_t button_until;
static int button_a;

static void open(uint64_t now) {
    if (!plat_load("clock", &h24, 1)) h24 = 0;
    button_until = now + 4000000;
    last_sec = -1;
}

// Tap anywhere to show the home button; tap the time to switch 12 and 24 hour.
static void touch(int type, int x, int y, uint64_t now) {
    if (type != UP) return;
    button_until = now + 4000000;
    if (hits(x, y, 100, 200, W - 200, 340)) {
        h24 = !h24;
        plat_save("clock", &h24, 1);
        last_sec = -1;
    }
}

static int draw(uint64_t now, int force) {
    Clock c;
    plat_clock(&c);
    int a = now + 500000 < button_until ? 255 : now < button_until ? (int)((button_until - now) * 255 / 500000) : 0;
    // Only animate just after each second and while the button fades.
    if (!force && c.sec == last_sec && c.ms > 450 && a == button_a) return 0;
    last_sec = c.sec;
    button_a = a;

    uint32_t top, bottom;
    sky(c.hour * 60 + c.min, &top, &bottom);
    gfx_gradient(top, bottom);

    char s[40];
    int hour = h24 ? c.hour : (c.hour + 11) % 12 + 1;
    int colon = gfx_text_w(F_CLOCK, ":"), base = 470;
    char hs[4], ms[4];
    put_num(hs, hour, h24 ? 2 : 1);
    put_num(ms, c.min, 2);
    int x = (W - gfx_text_w(F_CLOCK, hs) - colon - gfx_text_w(F_CLOCK, ms)) / 2;
    x = gfx_text(F_CLOCK, x, base, LEFT, hs, 0xffffff, 255);
    x = gfx_text(F_CLOCK, x, base - 28, LEFT, ":", 0xffffff, 200);
    x = gfx_text(F_CLOCK, x, base, LEFT, ms, 0xffffff, 255);
    if (!h24) gfx_text(F_UI, x + 8, base, LEFT, c.hour < 12 ? "AM" : "PM", 0xffffff, 220);

    date_text(&c, s);
    gfx_text(F_DATE, W / 2, 610, CENTER, s, 0xffffff, 235);

    // One mark per second; the newest one grows in.
    int grow = c.ms < 400 ? c.ms * 255 / 400 : 255;
    for (int i = 0; i < 60; i++) {
        int on = i < c.sec ? 255 : i == c.sec ? grow : 0;
        int h = 10 + on * 14 / 255;
        gfx_round(W / 2 - 60 * 8 + i * 16 + 5, 700 - h / 2, 6, h, 3, 0xffffff, 70 + on * 185 / 255);
    }
    if (a) draw_home_button(a, 0);
    return 1;
}

const App clock_app = {open, touch, draw};
