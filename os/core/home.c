#include "app.h"
#include "gfx.h"
#include "plat.h"

enum { CARD = 420, TOP = 250, GAP = 64, N = 2, X0 = (W - N * CARD - (N - 1) * GAP) / 2 };
static const struct { int app; const char *name; uint32_t color; } cards[N] = {
    {CLOCK, "Clock", 0x3d5afe}, {G2048, "2048", 0xf2a33a}};
static int pressed = -1, shown_minute;

static const char *const days[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
static const char *const months[] = {"January", "February", "March", "April", "May", "June", "July",
                                     "August", "September", "October", "November", "December"};

static char *put(char *p, const char *s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

void date_text(const Clock *c, char *out) {
    out = put(put(out, days[c->wday]), ", ");
    out = put(put(out, months[c->mon]), " ");
    put_num(out, c->mday, 1);
}

static int card_at(int x, int y) {
    for (int i = 0; i < N; i++)
        if (hits(x, y, X0 + i * (CARD + GAP), TOP, CARD, CARD)) return i;
    return -1;
}

static void open(uint64_t now) {
    (void)now;
    pressed = -1;
    shown_minute = -1;
}

static void touch(int type, int x, int y, uint64_t now) {
    (void)now;
    int at = card_at(x, y), was = pressed;
    if (type == DOWN) pressed = at;
    if (type == MOVE && at != pressed) pressed = -1;
    if (type == UP) {
        if (pressed >= 0 && at == pressed) app_switch(cards[at].app);
        pressed = -1;
    }
    if (pressed != was) shown_minute = -1;
}

static void icon_clock(int cx, int cy) {
    gfx_round(cx - 105, cy - 105, 210, 210, 105, 0xffffff, 255);
    for (int i = 0; i < 4; i++) {
        static const int8_t d[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
        gfx_line(cx + d[i][0] * 82, cy + d[i][1] * 82, cx + d[i][0] * 90, cy + d[i][1] * 90, 9, 0x9fb0ff, 255);
    }
    gfx_line(cx, cy, cx - 34, cy - 30, 13, 0x1d2a6b, 255);
    gfx_line(cx, cy, cx + 38, cy - 56, 9, 0x1d2a6b, 255);
    gfx_round(cx - 10, cy - 10, 20, 20, 10, 0x3d5afe, 255);
}

static void icon_2048(int cx, int cy) {
    static const char *const t[4] = {"2", "0", "4", "8"};
    static const uint32_t c[4] = {0xfff4dc, 0xffd98a, 0xff8f4a, 0xe8503a};
    for (int i = 0; i < 4; i++) {
        int x = cx - 107 + (i & 1) * 111, y = cy - 107 + (i >> 1) * 111;
        gfx_round(x, y, 103, 103, 20, c[i], 255);
        gfx_text(F_TILE_S, x + 51, y + 51 + gfx_cap(F_TILE_S) / 2, CENTER, t[i], i < 2 ? 0x6a4a1c : 0xffffff, 255);
    }
}

static int draw(uint64_t now, int force) {
    (void)now;
    Clock c;
    plat_clock(&c);
    int minute = c.hour * 60 + c.min;
    if (!force && minute == shown_minute) return 0;
    shown_minute = minute;
    uint32_t a, b;
    sky(minute, &a, &b);
    // Darkened, so white text reads well at any time of day.
    gfx_gradient(gfx_mix(a, 0x0a0d1a, 110), gfx_mix(b, 0x0a0d1a, 110));
    char s[40], *p = put_num(s, (c.hour + 11) % 12 + 1, 1);
    *p++ = ':';
    put_num(p, c.min, 2);
    gfx_text(F_TITLE, X0, 160, LEFT, s, 0xffffff, 255);
    date_text(&c, s);
    gfx_text(F_DATE, W - X0, 160, RIGHT, s, 0xffffff, 220);
    for (int i = 0; i < N; i++) {
        int x = X0 + i * (CARD + GAP), in = i == pressed ? 10 : 0;
        gfx_round(x + in, TOP + in, CARD - 2 * in, CARD - 2 * in, 52, cards[i].color, i == pressed ? 215 : 255);
        if (i) icon_2048(x + CARD / 2, TOP + 172);
        else icon_clock(x + CARD / 2, TOP + 172);
        gfx_text(F_DATE, x + CARD / 2, TOP + 372, CENTER, cards[i].name, 0xffffff, 255);
    }
    return 1;
}

const App home_app = {open, touch, draw};
