#include "app.h"
#include "gfx.h"
#include "plat.h"

enum { CW = 285, CH = 268, TOP = 216, GAP = 20, COLS = 4, PAGE = 8, X0 = (W - COLS * CW - (COLS - 1) * GAP) / 2 };
static const struct { int app; const char *name; uint32_t color; } cards[] = {
    {WEB, "Web", 0xe8643c}, {CLOCK, "Clock", 0x3d5afe}, {WEATHER, "Weather", 0x1f9bd6}, {G2048, "2048", 0xf2a33a},
    {MONITOR, "System", 0x1fa37a}, {CODE, "Code", 0x8a4fd8}, {SNAKE, "Snake", 0x2fa84f},
    {HUE, "Lights", 0xd9487d}, {DRAW, "Draw", 0x0f9aa8}};
enum { N = sizeof cards / sizeof *cards };
static int shown[N], count, page, from_x; // the cards that are switched on; a swipe turns the page
enum { GEAR = 100, GX = W - X0 - 84, GY = 82, GS = 84 }; // the settings button, next to the date
static int pressed = -1, shown_minute, shown_news, changed = -1; // changed: a card to redraw by itself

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

int home_card(int i, const char **name, uint32_t *color) {
    if (i >= N) return -1;
    *name = cards[i].name, *color = cards[i].color;
    return cards[i].app;
}

static int card_x(int i) { return X0 + (i % COLS) * (CW + GAP); }
static int card_y(int i) { return TOP + (i % PAGE / COLS) * (CH + GAP); }
static int page_end(void) { return count < (page + 1) * PAGE ? count : (page + 1) * PAGE; }

static int card_at(int x, int y) {
    if (hits(x, y, GX - 12, GY - 12, GS + 24, GS + 24)) return GEAR;
    for (int i = page * PAGE; i < page_end(); i++)
        if (hits(x, y, card_x(i), card_y(i), CW, CH)) return i;
    return -1;
}

static void open(uint64_t now) {
    (void)now;
    count = 0;
    for (int i = 0; i < N; i++) if (app_on(cards[i].app)) shown[count++] = i;
    if (page * PAGE >= count) page = 0;
    pressed = changed = -1;
    shown_minute = -1;
}

static void touch(int type, int x, int y, uint64_t now) {
    int at = card_at(x, y), was = pressed;
    (void)now;
    if (type == DOWN) pressed = at, from_x = x;
    if (type == MOVE && (at != pressed || x - from_x > 120 || from_x - x > 120)) pressed = -1; // a swipe, even within one card
    if (type == UP) {
        if (pressed >= 0 && at == pressed) {
            app_switch(at == GEAR ? SETTINGS : cards[shown[at]].app);
        } else if (x - from_x > 120 || from_x - x > 120) {
            int to = page + (x < from_x ? 1 : -1);
            if (to >= 0 && to * PAGE < count) page = to, shown_minute = -1;
        }
        pressed = -1;
    }
    if (pressed == was) return;
    if (changed >= 0 || (pressed >= 0 && was >= 0)) shown_minute = -1; // two cards at once
    changed = pressed >= 0 ? pressed : was;
}

static void icon(int app, int cx, int cy) {
    if (app == CLOCK) {
        gfx_round(cx - 68, cy - 68, 136, 136, 68, 0xffffff, 255);
        gfx_line(cx, cy, cx - 22, cy - 19, 10, 0x1d2a6b, 255);
        gfx_line(cx, cy, cx + 25, cy - 36, 7, 0x1d2a6b, 255);
        gfx_round(cx - 7, cy - 7, 14, 14, 7, 0x3d5afe, 255);
    } else if (app == WEATHER) {
        weather_icon(cx, cy, 0.95f, 2, 1);
    } else if (app == G2048) {
        static const char *const t[4] = {"2", "0", "4", "8"};
        static const uint32_t c[4] = {0xfff4dc, 0xffd98a, 0xff8f4a, 0xe8503a};
        for (int i = 0; i < 4; i++) {
            int x = cx - 70 + (i & 1) * 72, y = cy - 70 + (i >> 1) * 72;
            gfx_round(x, y, 68, 68, 14, c[i], 255);
            gfx_text(F_UI, x + 34, y + 34 + gfx_cap(F_UI) / 2, CENTER, t[i], i < 2 ? 0x6a4a1c : 0xffffff, 255);
        }
    } else if (app == WEB) { // a globe
        gfx_round(cx - 62, cy - 62, 124, 124, 62, 0xffffff, 255);
        gfx_round(cx - 53, cy - 53, 106, 106, 53, 0xe8643c, 255);
        gfx_fill(cx - 4, cy - 58, 8, 116, 0xffffff, 255), gfx_fill(cx - 58, cy - 4, 116, 8, 0xffffff, 255);
        for (int s = -1; s < 2; s += 2) for (int i = -5; i < 5; i++) {
            float a = i / 5.0f, b = (i + 1) / 5.0f;
            gfx_line(cx + s * 30 * (1 - a * a), cy + 57 * a, cx + s * 30 * (1 - b * b), cy + 57 * b, 7, 0xffffff, 255);
        }
    } else if (app == SNAKE) { // a snake, curling to an apple
        static const uint8_t px[6][2] = {{0, 2}, {1, 2}, {2, 2}, {2, 1}, {2, 0}, {3, 0}};
        for (int i = 0; i < 6; i++) gfx_round(cx - 72 + px[i][0] * 36, cy - 36 + px[i][1] * 36, 32, 32, 10, i == 5 ? 0xfff176 : 0xffffff, 255);
        gfx_round(cx + 44, cy + 28, 30, 30, 15, 0xff4d5e, 255);
    } else if (app == HUE) { // a bulb that shines
        static const signed char ray[5][2] = {{-10, 0}, {-7, -7}, {0, -10}, {7, -7}, {10, 0}};
        hue_bulb(cx, cy + 14, 1.1f, 0xffffff, 255);
        for (int i = 0; i < 5; i++) gfx_line(cx + ray[i][0] * 5.4f, cy + ray[i][1] * 5.4f, cx + ray[i][0] * 7.4f, cy + ray[i][1] * 7.4f, 8, 0xffe08a, 255);
    } else if (app == DRAW) { // a line on paper, and the pencil that drew it
        static const signed char p[7][2] = {{-60, 26}, {-46, 2}, {-30, 0}, {-22, 20}, {-8, 38}, {8, 34}, {16, 22}};
        gfx_round(cx - 84, cy - 62, 168, 124, 20, 0xffffff, 255);
        for (int i = 0; i < 6; i++) gfx_line(cx + p[i][0], cy + p[i][1], cx + p[i + 1][0], cy + p[i + 1][1], 10, 0xe5343d, 255);
        gfx_line(cx + 18, cy + 18, cx + 30, cy + 2, 8, 0x1d2a3b, 255);
        gfx_line(cx + 34, cy - 4, cx + 74, cy - 58, 24, 0xffb21f, 255);
    } else if (app == MONITOR) {
        static const uint8_t h[5] = {44, 78, 60, 112, 92};
        for (int i = 0; i < 5; i++) gfx_round(cx - 72 + i * 30, cy + 62 - h[i], 22, h[i], 8, 0xffffff, i == 3 ? 255 : 190);
    } else {
        gfx_round(cx - 88, cy - 62, 176, 124, 20, 0x1c1230, 255);
        gfx_line(cx - 58, cy - 26, cx - 32, cy, 9, 0xffffff, 255);
        gfx_line(cx - 32, cy, cx - 58, cy + 26, 9, 0xffffff, 255);
        gfx_line(cx - 10, cy + 28, cx + 36, cy + 28, 9, 0xd9b8ff, 255);
    }
}

static void gear(int cx, int cy, int on) {
    static const signed char tooth[8][2] = {{24, 0}, {17, 17}, {0, 24}, {-17, 17}, {-24, 0}, {-17, -17}, {0, -24}, {17, -17}};
    gfx_round(cx - GS / 2, cy - GS / 2, GS, GS, GS / 2, 0xffffff, on ? 90 : 38);
    for (int i = 0; i < 8; i++) gfx_line(cx + tooth[i][0] * 0.6f, cy + tooth[i][1] * 0.6f, cx + tooth[i][0], cy + tooth[i][1], 11, 0xffffff, 255);
    gfx_round(cx - 19, cy - 19, 38, 38, 19, 0xffffff, 255);
    gfx_round(cx - 8, cy - 8, 16, 16, 8, 0x3c4a68, 255);
}

static int draw(uint64_t now, int force) {
    (void)now;
    Clock c;
    plat_clock(&c);
    int minute = c.hour * 60 + c.min;
    if (weather_news() != shown_news) { // only that card, unless another one changed too
        shown_news = weather_news();
        for (int i = page * PAGE; i < page_end(); i++) if (cards[shown[i]].app == WEATHER) {
            if (changed >= 0 && changed != i) shown_minute = -1;
            changed = i;
        }
    }
    int only = !force && minute == shown_minute ? changed : -1;
    if (!force && minute == shown_minute && only < 0) return 0;
    changed = -1;
    if (only == GEAR) gfx_clip(GX, GY, GX + GS, GY + GS);
    else if (only >= 0) gfx_clip(card_x(only), card_y(only), card_x(only) + CW, card_y(only) + CH);
    shown_minute = minute;
    uint32_t a, b;
    sky(minute, &a, &b);
    // Darkened, so white text reads well at any time of day.
    gfx_gradient(gfx_mix(a, 0x0a0d1a, 110), gfx_mix(b, 0x0a0d1a, 110));
    char s[40], *p = put_num(s, (c.hour + 11) % 12 + 1, 1);
    *p++ = ':';
    put_num(p, c.min, 2);
    gfx_text(F_TITLE, X0, 146, LEFT, s, 0xffffff, 255);
    date_text(&c, s);
    gfx_text(F_DATE, GX - 28, 146, RIGHT, s, 0xffffff, 220);
    gear(GX + GS / 2, GY + GS / 2, pressed == GEAR);
    for (int i = page * PAGE; i < page_end(); i++) {
        if (only >= 0 && i != only) continue;
        int x = card_x(i), y = card_y(i), in = i == pressed ? 8 : 0;
        if (cards[shown[i]].app == WEATHER && weather_card(x, y, CW, CH, in, i == pressed ? 215 : 255)) continue;
        gfx_round(x + in, y + in, CW - 2 * in, CH - 2 * in, 44, cards[shown[i]].color, i == pressed ? 215 : 255);
        icon(cards[shown[i]].app, x + CW / 2, y + 102);
        gfx_text(F_DATE, x + CW / 2, y + 238, CENTER, cards[shown[i]].name, 0xffffff, 255);
    }
    for (int i = 0, n = (count + PAGE - 1) / PAGE; n > 1 && i < n; i++) gfx_round(W / 2 - n * 14 + i * 28, 778, 12, 12, 6, 0xffffff, i == page ? 255 : 90);
    return 1;
}

const App home_app = {open, touch, draw};
