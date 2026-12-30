#include "app.h"
#include "gfx.h"
#include "hub.h"
#include "plat.h"

static const App *const apps[] = {&home_app, &clock_app, &g2048_app, &weather_app, &monitor_app, &code_app, &settings_app, &web_app, &snake_app, &hue_app, &draw_app};
const char *const app_names[APPS] = {"home", "clock", "2048", "weather", "monitor", "code", "settings", "web", "snake", "hue", "draw"};
static int cur, next = -1, force, corner, home_down;

// Apps switched off in Settings, by name: a new version may number them differently, or not have one.
enum { OFF_MAX = 16, NAME = 12 };
static char off[OFF_MAX][NAME];
static int off_read;

static int off_at(const char *name) { // its place, or the first free one if name is ""
    if (!off_read) off_read = 1, plat_load("apps off", off, sizeof off);
    for (int i = 0; i < OFF_MAX; i++) {
        int k = 0;
        while (k < NAME - 1 && name[k] && off[i][k] == name[k]) k++;
        if (!name[k] && !off[i][k]) return i;
    }
    return -1;
}

int app_on(int which) { return off_at(app_names[which]) < 0; }

void app_set(int which, int on) {
    int i = off_at(app_names[which]);
    if (on == (i < 0) || (!on && (i = off_at("")) < 0)) return;
    for (int k = 0; k < NAME; k++) off[i][k] = 0;
    for (int k = 0; !on && k < NAME - 1 && app_names[which][k]; k++) off[i][k] = app_names[which][k];
    plat_save("apps off", off, sizeof off);
}

int hits(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && x < rx + rw && y >= ry && y < ry + rh; }

char *put_num(char *s, unsigned v, int min_digits) {
    char t[12];
    int n = 0;
    do t[n++] = '0' + v % 10; while ((v /= 10) || n < min_digits);
    while (n) *s++ = t[--n];
    *s = 0;
    return s;
}

// Background colours through the day, blended between these hours.
void sky(int m, uint32_t *top, uint32_t *bottom) {
    static const struct { int m; uint32_t a, b; } k[] = {
        {0, 0x05070f, 0x101a38},    {300, 0x080b1c, 0x26284f},  {390, 0x2b2a5c, 0xc26a5a},
        {480, 0x2f6aa8, 0x9cc3d8},  {720, 0x2273b8, 0x86bfe0},  {960, 0x2c66a4, 0xc4b48e},
        {1080, 0x2a2a62, 0xd07048}, {1170, 0x141638, 0x5a3560}, {1290, 0x080b1c, 0x1b2148},
        {1440, 0x05070f, 0x101a38}};
    int i = 0;
    while (m >= k[i + 1].m) i++;
    int t = (m - k[i].m) * 255 / (k[i + 1].m - k[i].m);
    *top = gfx_mix(k[i].a, k[i + 1].a, t);
    *bottom = gfx_mix(k[i].b, k[i + 1].b, t);
}

void draw_home_button(int a, int pressed) {
    gfx_round(24, 24, 88, 88, 44, 0xffffff, a * (pressed ? 90 : 38) / 255);
    // A little house.
    gfx_line(48, 68, 68, 49, 6, 0xffffff, a);
    gfx_line(68, 49, 88, 68, 6, 0xffffff, a);
    gfx_line(54, 66, 54, 86, 6, 0xffffff, a);
    gfx_line(82, 66, 82, 86, 6, 0xffffff, a);
    gfx_line(54, 86, 82, 86, 6, 0xffffff, a);
}

void app_line(const char *s) {
    if (s[0] == 'W' && s[1] == 'X' && s[2] == ' ') weather_line(s + 3);
    if (s[0] == 'A' && !hub_ready()) code_line(s + 1); // the PC's agent, unless we ask through GitHub
}

void app_redraw(void) { force = 1; }
int app_secret(void) { return (cur == SETTINGS && settings_secret()) || (cur == CODE && code_secret()); }

static struct { int x, y, w, h; } parts[6];
static int nparts, whole;

void redraw_all(void) { whole = 1; }

void redraw(int x, int y, int w, int h) {
    if (nparts == 6) whole = 1;
    else parts[nparts].x = x, parts[nparts].y = y, parts[nparts].w = w, parts[nparts++].h = h;
}

int redraw_next(int all) {
    if (all || whole) return whole = nparts = 0, 1;
    if (!nparts) return 0;
    gfx_clip(parts[0].x, parts[0].y, parts[0].x + parts[0].w, parts[0].y + parts[0].h);
    nparts--;
    for (int i = 0; i < nparts; i++) parts[i] = parts[i + 1];
    return 1;
}

// Turns the picture after half a second clearly the other way up. Lying flat, or
// standing on a short side, keeps it as it was.
static int flipped;

int app_turned(void) {
    int was;
    if (plat_load("turned", &was, sizeof was)) flipped = was == 1;
    return flipped;
}

int app_tilt(int up, uint64_t now) {
    static uint64_t since;
    int want = up > 250 ? 0 : up < -250 ? 1 : flipped;
    if (want == flipped) since = 0;
    else if (!since) since = now;
    else if (now - since >= 500000) {
        flipped = want;
        plat_save("turned", &flipped, sizeof flipped);
        since = 0;
        force = 1;
    }
    return flipped;
}

void app_switch(int which) { next = which; }
int app_current(void) { return cur; }

void app_start(int which, uint64_t now) {
    cur = which;
    next = -1;
    force = 1;
    saver_awake(now);
    apps[cur]->open(now);
}

void app_touch(int type, int x, int y, uint64_t now) {
    if (saver_touch(type, now)) return;
    // The home corner works in every app, so no app can trap you.
    if (cur != HOME) {
        int in = hits(x, y, 0, 0, 136, 136);
        if (type == DOWN && in) {
            home_down = 1;
            corner = 1;
        }
        if (home_down) {
            if (type == UP) {
                home_down = 0;
                force = 1;
                if (in) app_switch(HOME);
            }
            return;
        }
    }
    apps[cur]->touch(type, x, y, now);
}

int app_draw(uint64_t now) {
    hub_poll(now, cur == CODE, cur == SETTINGS && !saver_on());
    hue_poll(now, cur == HUE && !saver_on());
    weather_poll(now, saver_on() || cur == WEATHER || cur == HOME || cur == CLOCK);
    if (next >= 0) app_start(next, now);
    // Not over the clock, which is there to be looked at, nor while typing a password or waiting for Claude.
    saver_poll(now, cur != CLOCK && !app_secret() && !(cur == CODE && hub_busy()));
    int f = force;
    gfx_clip(0, 0, W, H);
    force = 0;
    if (saver_on()) return corner = 0, saver_draw(now, f);
    if (corner && !f) { // show the pressed home button at once, and the rest one frame later
        gfx_clip(0, 0, 136, 136);
        f = force = 1;
    }
    corner = 0;
    int drew = apps[cur]->draw(now, f);
    if (drew && home_down) draw_home_button(255, 1);
    return drew;
}
