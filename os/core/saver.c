// The screensaver: which one, when it starts, and the plain one with the time and the weather. news.c has the other.
// It lies over the app that was open, which goes on after a touch.
#include "app.h"
#include "gfx.h"
#include "plat.h"

void date_text(const Clock *c, char *out);

static struct { int which, minutes; } set = {SAVER_WEATHER, 5};
static int loaded, on, swallow, shown_minute, shown_weather;
static uint64_t touched;

static void load(void) {
    if (loaded) return;
    loaded = 1;
    if (!plat_load("saver", &set, sizeof set) || set.which < 0 || set.which >= SAVERS || set.minutes < 1 || set.minutes > 600) set.which = SAVER_WEATHER, set.minutes = 5;
}

int saver_which(int to) {
    load();
    if (to >= 0 && to < SAVERS && to != set.which) {
        set.which = to;
        if (to != SAVER_SHOW) plat_save("saver", &set, sizeof set); // a trial: after a restart it is as it was
    }
    return set.which;
}

int saver_minutes(int to) {
    load();
    if (to > 0 && to != set.minutes) set.minutes = to, plat_save("saver", &set, sizeof set);
    return set.minutes;
}

int saver_on(void) { return on; }
void saver_awake(uint64_t now) { touched = now; }

void saver_show(uint64_t now) {
    load();
    if (set.which == SAVER_OFF) return;
    on = 1, shown_minute = -1;
    if (set.which == SAVER_NEWS) news_open(now);
    if (set.which == SAVER_SHOW) show_open(now);
    app_redraw();
}

void saver_poll(uint64_t now, int allowed) {
    load();
    if (!allowed) touched = now;
    else if (!on && now > touched && now - touched >= (uint64_t)set.minutes * 60000000) saver_show(now);
}

int saver_touch(int type, uint64_t now) { // 1 if this touch only woke the frame
    touched = now;
    if (on && type == DOWN) on = 0, swallow = 1, app_redraw();
    if (!swallow) return on;
    if (type == UP) swallow = 0;
    return 1;
}

int saver_draw(uint64_t now, int force) {
    if (set.which == SAVER_NEWS) return news_draw(now, force);
    if (set.which == SAVER_SHOW) return show_draw(now, force);
    Clock c;
    plat_clock(&c);
    int minute = c.hour * 60 + c.min;
    if (!force && minute == shown_minute && weather_news() == shown_weather) return 0;
    shown_minute = minute, shown_weather = weather_news();
    uint32_t a, b;
    sky(minute, &a, &b);
    gfx_gradient(gfx_mix(a, 0x05070f, 120), gfx_mix(b, 0x05070f, 120));
    uint8_t h24 = 0;
    if (!plat_load("clock", &h24, 1)) h24 = 0;
    char s[40], *p = put_num(s, h24 ? c.hour : (c.hour + 11) % 12 + 1, h24 ? 2 : 1);
    *p++ = ':';
    put_num(p, c.min, 2);
    gfx_text(F_CLOCK, W / 2, 400, CENTER, s, 0xffffff, 255);
    date_text(&c, s);
    gfx_text(F_DATE, W / 2, 500, CENTER, s, 0xffffff, 215);
    weather_row(W / 2, 640);
    return 1;
}
