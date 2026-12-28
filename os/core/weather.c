#include "app.h"
#include "gfx.h"
#include "plat.h"

enum { HOURS = 12, DAYS = 6 };
typedef struct {
    int when, now, feels, humidity, wind, code, day; // temperatures in Fahrenheit, wind in mph
    struct { int hour, temp, code, day; } h[HOURS];
    struct { int wday, hi, lo, code, rain; } d[DAYS];
    char place[40];
    int celsius, valid;
} Weather;

static Weather w;
static int dirty = 1, loaded, was_linked;

static const char *next_int(const char *s, int *out) {
    int neg = 0, v = 0, digits = 0;
    while (*s == ' ') s++;
    if (*s == '-') neg = 1, s++;
    while (*s >= '0' && *s <= '9' && digits < 10) v = (int)((unsigned)v * 10 + (*s++ - '0')), digits++;
    if (!digits) return 0;
    *out = neg ? -v : v;
    return s;
}

static void load(void) {
    if (loaded) return;
    loaded = 1;
    if (!plat_load("weather", &w, sizeof w)) __builtin_memset(&w, 0, sizeof w);
    w.place[sizeof w.place - 1] = 0;
}

// All the numbers in the order of the struct, then the place name.
void weather_line(const char *s) {
    load();
    Weather n = {0};
    int *v = &n.when;
    enum { COUNT = 7 + HOURS * 4 + DAYS * 5 };
    for (int i = 0; i < COUNT; i++)
        if (!(s = next_int(s, &v[i]))) return; // a damaged line changes nothing
    for (int i = 0; i < DAYS; i++)
        if (n.d[i].wday < 0 || n.d[i].wday > 6) return;
    while (*s == ' ') s++;
    for (int i = 0; s[i] && i < (int)sizeof n.place - 1; i++) n.place[i] = s[i];
    n.celsius = w.celsius;
    n.valid = 1;
    w = n;
    plat_save("weather", &w, sizeof w);
    dirty = 1;
}

static void cloud(float x, float y, float s, uint32_t c) {
    gfx_round((int)(x - 62 * s), (int)(y - 6 * s), (int)(124 * s), (int)(48 * s), (int)(24 * s), c, 255);
    gfx_round((int)(x - 44 * s), (int)(y - 34 * s), (int)(56 * s), (int)(56 * s), (int)(28 * s), c, 255);
    gfx_round((int)(x - 14 * s), (int)(y - 48 * s), (int)(66 * s), (int)(66 * s), (int)(33 * s), c, 255);
}

static void sun(float x, float y, float s, int day) {
    if (!day) {
        gfx_crescent(x, y, 44 * s, 0xf4ecc8, 255);
        return;
    }
    static const float d[8][2] = {{1, 0}, {.707f, .707f}, {0, 1}, {-.707f, .707f}, {-1, 0}, {-.707f, -.707f}, {0, -1}, {.707f, -.707f}};
    for (int i = 0; i < 8; i++)
        gfx_line(x + d[i][0] * 48 * s, y + d[i][1] * 48 * s, x + d[i][0] * 62 * s, y + d[i][1] * 62 * s, 8 * s, 0xffd34d, 255);
    int r = (int)(36 * s);
    gfx_round((int)x - r, (int)y - r, 2 * r, 2 * r, r, 0xffd34d, 255);
}

// Weather codes are the WMO ones that Open-Meteo uses.
void weather_icon(float x, float y, float s, int code, int day) {
    if (code <= 1) return sun(x, y, s, day);
    if (code == 2) {
        sun(x + 28 * s, y - 22 * s, s * 0.8f, day);
        return cloud(x - 8 * s, y + 18 * s, s * 0.95f, 0xffffff);
    }
    if (code == 45 || code == 48) {
        for (int i = 0; i < 4; i++)
            gfx_line(x + (i & 1 ? -40 : -56) * s, y + (i * 26 - 39) * s, x + (i & 1 ? 56 : 40) * s, y + (i * 26 - 39) * s, 10 * s, 0xe4e9f0, 230);
        return;
    }
    if (code == 3) return cloud(x, y, s, 0xe4e9f0);
    int snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    cloud(x, y - 14 * s, s, code >= 95 ? 0xaab3c4 : 0xd3dae6);
    if (code >= 95) {
        gfx_line(x + 8 * s, y + 24 * s, x - 10 * s, y + 46 * s, 8 * s, 0xffd34d, 255);
        gfx_line(x - 10 * s, y + 46 * s, x + 10 * s, y + 46 * s, 8 * s, 0xffd34d, 255);
        gfx_line(x + 10 * s, y + 46 * s, x - 6 * s, y + 68 * s, 8 * s, 0xffd34d, 255);
        return;
    }
    for (int i = -1; i <= 1; i++) {
        float px = x + i * 34 * s, py = y + (i ? 46 : 56) * s;
        if (snow) gfx_line(px, py, px, py, 14 * s, 0xffffff, 255);
        else gfx_line(px + 5 * s, py - 10 * s, px - 5 * s, py + 12 * s, 8 * s, 0x7cc7ff, 255);
    }
}

static const char *words(int c, int day) {
    if (c == 0) return day ? "Sunny" : "Clear";
    if (c == 1) return day ? "Mostly sunny" : "Mostly clear";
    if (c == 2) return "Partly cloudy";
    if (c == 3) return "Cloudy";
    if (c == 45 || c == 48) return "Fog";
    if (c >= 51 && c <= 57) return "Drizzle";
    if (c >= 61 && c <= 67) return "Rain";
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return "Snow";
    if (c >= 80 && c <= 82) return "Showers";
    if (c >= 95) return "Thunderstorm";
    return "";
}

static int deg(int f) {
    if (!w.celsius) return f;
    int c = (f - 32) * 10;
    return (c + (c < 0 ? -9 : 9)) / 18;
}

static char *temp(char *s, int f) {
    int t = deg(f);
    if (t < 0) *s++ = '-', t = -t;
    return put_num(s, t, 1);
}

// Draws a temperature with a small ring as the degree sign.
static int temp_text(int font, int x, int y, int align, int f) {
    char s[8];
    temp(s, f);
    int cap = gfx_cap(font), r = cap / 7 + 1, end = gfx_text(font, x, y, align, s, 0xffffff, 255);
    float cx = end + r + 1, cy = y - cap + r;
    for (int i = 0; i < 12; i++) {
        static const float c[12] = {1, .866f, .5f, 0, -.5f, -.866f, -1, -.866f, -.5f, 0, .5f, .866f};
        int j = (i + 1) % 12;
        gfx_line(cx + c[i] * r, cy + c[(i + 9) % 12] * r, cx + c[j] * r, cy + c[(j + 9) % 12] * r, 1 + r * 0.4f, 0xffffff, 255);
    }
    return end + 2 * r;
}

static void open(uint64_t now) {
    (void)now;
    load();
    dirty = 1;
}

static void touch(int type, int x, int y, uint64_t now) {
    (void)now;
    if (type != UP || !hits(x, y, 40, 130, 760, 290)) return;
    w.celsius = !w.celsius;
    plat_save("weather", &w, sizeof w);
    dirty = 1;
}

static void hour_text(char *s, int h) {
    char *p = put_num(s, (h + 11) % 12 + 1, 1);
    *p++ = ' ';
    *p++ = h < 12 ? 'A' : 'P';
    *p++ = 'M';
    *p = 0;
}

static int draw(uint64_t now, int force) {
    (void)now;
    int link = plat_link();
    if (!force && !dirty && link == was_linked) return 0;
    dirty = 0;
    was_linked = link;
    int gray = w.code >= 3;
    if (!w.valid || w.day) gfx_gradient(gray ? 0x44586e : 0x2273b8, gray ? 0x77889a : 0x6fb0d8);
    else gfx_gradient(0x0a0e22, gray ? 0x2b3346 : 0x24305c);
    draw_home_button(255, 0);
    if (!w.valid) {
        gfx_text(F_DATE, W / 2, 400, CENTER, "No weather yet", 0xffffff, 255);
        gfx_text(F_UI, W / 2, 460, CENTER, link ? "Waiting for the PC" : "Start the bridge on your PC", 0xffffff, 200);
        return 1;
    }
    gfx_text(F_DATE, 150, 88, LEFT, w.place, 0xffffff, 255);
    char s[24];
    if (!link) gfx_text(F_SMALL, W - 40, 80, RIGHT, "PC not connected, may be old", 0xffffff, 190);

    weather_icon(190, 270, 1.7f, w.code, w.day);
    temp_text(F_TEMP, 350, 335, LEFT, w.now);
    gfx_text(F_DATE, 356, 408, LEFT, words(w.code, w.day), 0xffffff, 255);

    gfx_round(820, 130, 420, 280, 30, 0x000000, 45);
    static const char *const label[4] = {"Feels like", "High / low", "Humidity", "Wind"};
    for (int i = 0; i < 4; i++) {
        int y = 186 + i * 62;
        gfx_text(F_UI, 850, y, LEFT, label[i], 0xffffff, 200);
        char *p = s;
        if (i == 0) p = temp(s, w.feels);
        if (i == 1) {
            p = temp(s, w.d[0].hi);
            *p++ = ' ', *p++ = '/', *p++ = ' ';
            p = temp(p, w.d[0].lo);
        }
        if (i == 2) p = put_num(s, w.humidity, 1), *p++ = '%', *p = 0;
        if (i == 3) {
            p = put_num(s, w.celsius ? w.wind * 1609 / 1000 : w.wind, 1);
            const char *u = w.celsius ? " km/h" : " mph";
            while ((*p++ = *u++)) {}
        }
        gfx_text(F_UI, 1210, y, RIGHT, s, 0xffffff, 255);
    }

    gfx_round(40, 430, 1200, 170, 30, 0x000000, 45);
    for (int i = 0; i < HOURS; i++) {
        int x = 40 + 50 + i * 100;
        hour_text(s, w.h[i].hour);
        gfx_text(F_SMALL, x, 470, CENTER, i ? s : "Now", 0xffffff, 200);
        weather_icon(x, 515, 0.42f, w.h[i].code, w.h[i].day);
        temp_text(F_UI, x - 4, 583, CENTER, w.h[i].temp);
    }
    gfx_round(40, 616, 1200, 160, 30, 0x000000, 45);
    static const char *const days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    for (int i = 0; i < DAYS; i++) {
        int x = 40 + 100 + i * 200;
        gfx_text(F_UI, x, 660, CENTER, i ? days[w.d[i].wday] : "Today", 0xffffff, 255);
        weather_icon(x - 48, 715, 0.5f, w.d[i].code, 1);
        temp_text(F_UI, x + 6, 712, LEFT, w.d[i].hi);
        temp_text(F_SMALL, x + 6, 750, LEFT, w.d[i].lo);
    }
    return 1;
}

const App weather_app = {open, touch, draw};
