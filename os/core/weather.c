// The weather. With a place of its own the frame asks Open-Meteo for it; otherwise the PC bridge tells.
#include "app.h"
#include "gfx.h"
#include "http.h"
#include "json.h"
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
static struct { char lat[12], lon[12], name[40]; } place; // sent to Open-Meteo, and to nobody else
static int request, failures, was_old; // request: 0 when none is under way
static uint64_t next_at, came_at;
static int news = 1; // goes up with each change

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
    if (!plat_load("place", &place, sizeof place)) __builtin_memset(&place, 0, sizeof place);
    place.lat[11] = place.lon[11] = place.name[39] = 0;
}

static void take(Weather *n) {
    n->celsius = w.celsius;
    n->valid = 1;
    w = *n;
    plat_save("weather", &w, sizeof w);
    dirty = 1, news++;
}

// All the numbers in the order of the struct, then the place name.
void weather_line(const char *s) {
    load();
    if (place.lat[0]) return;
    Weather n = {0};
    int *v = &n.when;
    enum { COUNT = 7 + HOURS * 4 + DAYS * 5 };
    for (int i = 0; i < COUNT; i++)
        if (!(s = next_int(s, &v[i]))) return; // a damaged line changes nothing
    for (int i = 0; i < DAYS; i++)
        if (n.d[i].wday < 0 || n.d[i].wday > 6) return;
    while (*s == ' ') s++;
    for (int i = 0; s[i] && i < (int)sizeof n.place - 1; i++) n.place[i] = s[i];
    take(&n);
}

static const char *word(const char *s, char *out, int size) { // up to a space; "" if it does not fit
    int n = 0;
    while (*s == ' ') s++;
    for (; *s > ' '; s++) if (n < size) out[n++] = *s;
    out[n < size ? n : 0] = 0;
    return s;
}

int weather_place(const char *s) { // "47.6 -122.3 Name". Nothing: back to what the PC says
    load();
    __builtin_memset(&place, 0, sizeof place);
    s = word(word(s, place.lat, sizeof place.lat), place.lon, sizeof place.lon);
    while (*s == ' ') s++;
    for (int i = 0; s[i] >= ' ' && i < 39; i++) place.name[i] = s[i];
    int good = place.lat[0] && place.lon[0] && place.name[0];
    for (int k = 0; k < 2; k++) for (const char *p = k ? place.lon : place.lat; *p; p++) if (!((*p >= '0' && *p <= '9') || *p == '.' || *p == '-')) good = 0;
    if (!good) __builtin_memset(&place, 0, sizeof place);
    plat_save("place", &place, sizeof place);
    next_at = came_at = 0, failures = 0;
    return good;
}

static int rounded(const char *s) { // a number like -3.7; 0 if there is none
    int minus = s && *s == '-', v = 0;
    if (!s) return 0;
    for (s += minus; *s >= '0' && *s <= '9' && v < 200000000; s++) v = v * 10 + *s - '0';
    if (*s == '.' && s[1] >= '5' && s[1] <= '9') v++;
    return minus ? -v : v;
}

static const char *item(const char *list, int i) { // of an array; 0 if it is not that long
    if (!list || *list != '[') return 0;
    for (list = json_blank(list + 1); *list && *list != ']'; list = json_blank(list + 1)) {
        if (!i--) return list;
        list = json_blank(json_after(list));
        if (*list != ',') return 0;
    }
    return 0;
}

static int read_answer(const char *s) { // 1 if all of it was there
    static const char *const now_names[7] = {"time", "temperature_2m", "apparent_temperature", "relative_humidity_2m", "wind_speed_10m", "weather_code", "is_day"};
    static const char *const hour_names[4] = {"time", "temperature_2m", "weather_code", "is_day"};
    static const char *const day_names[5] = {"time", "temperature_2m_max", "temperature_2m_min", "weather_code", "precipitation_probability_max"};
    const char *offset = json_member(s, "utc_offset_seconds"), *c = json_member(s, "current"), *h = json_member(s, "hourly"), *d = json_member(s, "daily"), *lists[5];
    if (!offset || !c || !h || !d) return 0;
    Weather n = {0};
    int ahead = rounded(offset), first = -1, *v = &n.when;
    if (ahead < -50400 || ahead > 50400) return 0;
    for (int i = 0; i < 7; i++) {
        const char *at = json_member(c, now_names[i]);
        if (!at) return 0;
        v[i] = i ? rounded(at) : (int)json_number(at);
    }
    for (int k = 0; k < 4; k++) if (!(lists[k] = json_member(h, hour_names[k]))) return 0;
    for (const char *t; (t = item(lists[0], first + 1)) && (int)json_number(t) <= n.when;) first++;
    if (first < 0 || !item(lists[0], first + HOURS - 1)) return 0;
    for (int i = 0; i < HOURS; i++) {
        n.h[i].hour = (int)(((uint32_t)json_number(item(lists[0], first + i)) + (uint32_t)ahead) / 3600 % 24);
        n.h[i].temp = rounded(item(lists[1], first + i)), n.h[i].code = rounded(item(lists[2], first + i)), n.h[i].day = rounded(item(lists[3], first + i));
    }
    for (int k = 0; k < 5; k++) if (!(lists[k] = json_member(d, day_names[k]))) return 0;
    if (!item(lists[0], DAYS - 1)) return 0;
    for (int i = 0; i < DAYS; i++) {
        n.d[i].wday = (int)((((uint32_t)json_number(item(lists[0], i)) + (uint32_t)ahead) / 86400 + 4) % 7); // 1 Jan 1970 was a Thursday
        n.d[i].hi = rounded(item(lists[1], i)), n.d[i].lo = rounded(item(lists[2], i)), n.d[i].code = rounded(item(lists[3], i)), n.d[i].rain = rounded(item(lists[4], i));
    }
    __builtin_memcpy(n.place, place.name, sizeof n.place);
    take(&n);
    plat_zone(ahead); // also when summer time starts or ends
    return 1;
}

// calm: nothing is going on that a hiccup of 30 ms would spoil.
void weather_poll(uint64_t now, int calm) {
    enum { EVERY = 1800000000 };
    int joined;
    load();
    if (request) {
        int s = http_state(request);
        if (s == HTTP_BUSY) return;
        request = 0, dirty = 1;
        if (s == HTTP_DONE && http_status == 200 && read_answer(http_body)) {
            if (!came_at) plat_log("weather: here from the internet");
            came_at = now, next_at = now + EVERY, failures = 0;
        } else next_at = now + (++failures < 4 ? 20000000 : 300000000);
        return;
    }
    if (!calm || !place.lat[0] || now < next_at || !http_idle()) return;
    plat_network(&joined);
    if (!joined || !plat_utc()) { // without the time no secure connection
        next_at = now + 1000000;
        return;
    }
    static char url[500];
    static const char *const parts[] = {"https://api.open-meteo.com/v1/forecast?latitude=", place.lat, "&longitude=", place.lon,
        "&timezone=auto&timeformat=unixtime&forecast_days=6&temperature_unit=fahrenheit&wind_speed_unit=mph"
        "&current=temperature_2m,apparent_temperature,relative_humidity_2m,wind_speed_10m,weather_code,is_day"
        "&hourly=temperature_2m,weather_code,is_day&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"};
    char *p = url;
    for (int i = 0; i < 5; i++) for (const char *s = parts[i]; *s; s++) *p++ = *s;
    *p = 0;
    request = http_get(url);
}

static int hours_old(void) { // of the forecast, once that is known and worth telling
    uint32_t t = plat_utc();
    return place.lat[0] && w.valid && t > (uint32_t)w.when + 7200 ? (int)((t - (uint32_t)w.when) / 3600) : 0;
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
    load();
    if (now - came_at > 600000000 && !failures) next_at = now;
    dirty = 1;
}

static void touch(int type, int x, int y, uint64_t now) {
    (void)now;
    if (type != UP || !hits(x, y, 40, 130, 760, 290)) return;
    w.celsius = !w.celsius;
    plat_save("weather", &w, sizeof w);
    dirty = 1, news++;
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
    int link = plat_link(), old = hours_old(), own = place.lat[0] != 0;
    if (!force && !dirty && link == was_linked && old == was_old) return 0;
    dirty = 0;
    was_old = old;
    was_linked = link;
    int gray = w.code >= 3;
    if (!w.valid || w.day) gfx_gradient(gray ? 0x44586e : 0x2273b8, gray ? 0x77889a : 0x6fb0d8);
    else gfx_gradient(0x0a0e22, gray ? 0x2b3346 : 0x24305c);
    draw_home_button(255, 0);
    if (!w.valid) {
        gfx_text(F_DATE, W / 2, 400, CENTER, "No weather yet", 0xffffff, 255);
        gfx_text(F_UI, W / 2, 460, CENTER, own ? failures ? "The forecast did not come. Trying again" : "Fetching it. The frame has to be on Wi-Fi" : link ? "Waiting for the PC" : "Start the bridge on your PC", 0xffffff, 200);
        return 1;
    }
    gfx_text(F_DATE, 150, 88, LEFT, w.place, 0xffffff, 255);
    char s[32];
    if (old) {
        const char *a = "Updated ", *b = old < 48 ? " hours ago" : " days ago";
        char *p = s;
        while (*a) *p++ = *a++;
        for (p = put_num(p, (unsigned)(old < 48 ? old : old / 24 > 99 ? 99 : old / 24), 1); (*p++ = *b++);) {}
        gfx_text(F_SMALL, W - 40, 80, RIGHT, s, 0xffffff, 190);
    }
    if (!link && !own) gfx_text(F_SMALL, W - 40, 80, RIGHT, "PC not connected, may be old", 0xffffff, 190);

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

// ---- the card on the home screen -----------------------------------------

int weather_news(void) { return news; }

static int falls(int code) { return code >= 51; } // rain, snow or thunder

static const char *next_change(char *out) { // "Rain at 2 PM", or the high and low when nothing changes
    int now = falls(w.h[0].code) || falls(w.code), i = 1;
    while (i < HOURS && falls(w.h[i].code) == now) i++;
    if (i == HOURS) return 0;
    const char *s = now ? "Dry" : words(w.h[i].code, 1);
    char *p = out;
    if (w.h[i].code >= 95 && !now) s = "Storm";
    while (*s) *p++ = *s++;
    for (s = " at "; *s;) *p++ = *s++;
    hour_text(p, w.h[i].hour);
    return out;
}

static int current(void) { // a forecast worth showing
    load();
    return w.valid && (place.lat[0] ? hours_old() <= 6 : plat_utc() <= (uint32_t)w.when + 6 * 3600);
}

void weather_row(int cx, int y) { // for the screensaver: one line, y is its middle
    if (!current()) return;
    char s[40], then[24], *p = s;
    for (const char *t = words(w.code, w.day); *t;) *p++ = *t++;
    *p = 0;
    const char *next = next_change(then);
    char deg[8];
    temp(deg, w.now);
    int say = gfx_text_w(F_DATE, s), more = next ? gfx_text_w(F_UI, next) : 0, wide = 130 + gfx_text_w(F_TITLE, deg) + 60 + (say > more ? say : more);
    int x = cx - wide / 2;
    weather_icon(x + 52, y, 0.85f, w.code, w.day);
    x = temp_text(F_TITLE, x + 130, y + gfx_cap(F_TITLE) / 2, LEFT, w.now) + 34;
    gfx_text(F_DATE, x, next ? y - 2 : y + gfx_cap(F_DATE) / 2, LEFT, s, 0xffffff, 255);
    if (next) gfx_text(F_UI, x, y + 42, LEFT, next, 0xffffff, 200);
}

const char *weather_at(int lon) { return load(), lon ? place.lon : place.lat; }

int weather_say(char *out, int size) {
    if (!current() || size < 200) return 0;
    Clock c;
    plat_clock(&c);
    char *p = out, then[24], what[20];
    int k = 0, late = c.hour >= 17;
    for (const char *s = words(w.code, w.day); *s; s++) what[k++] = (char)(*s | 32);
    what[k] = 0;
    const char *next = next_change(then), *bits[] = {"It's ", 0, w.code >= 95 ? " degrees with a " : w.code >= 45 ? " degrees with " : " degrees and ", what, next ? ". " : "", next ? next : "",
        late ? ". Tomorrow, a high of " : ". Today, a high of ", 0, " and a low of ", 0, "."};
    int numbers[] = {w.now, w.d[late].hi, w.d[late].lo}, n = 0;
    for (int i = 0; i < 11; i++) {
        if (!bits[i]) p = temp(p, numbers[n++]);
        else for (const char *s = bits[i]; *s;) *p++ = *s++;
    }
    *p = 0;
    return 1;
}

int weather_code(void) { return current() ? w.code : 0; }

void weather_hours(int x, int y, int wide) {
    for (int i = 0, step = wide / HOURS; i < HOURS; i++) {
        int cx = x + i * step + step / 2;
        char s[12];
        hour_text(s, w.h[i].hour);
        gfx_text(F_SMALL, cx, y + 30, CENTER, i ? s : "Now", 0xffffff, 210);
        weather_icon((float)cx, (float)y + 76, .42f, w.h[i].code, w.h[i].day);
        temp_text(F_UI, cx - 4, y + 143, CENTER, w.h[i].temp);
    }
}

void weather_days(int x, int y, int wide) {
    static const char *const names[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    for (int i = 0, step = wide / 5; i < 5; i++) {
        int cx = x + i * step + step / 2;
        gfx_text(F_SMALL, cx, y + 20, CENTER, i ? names[w.d[i].wday] : "Today", 0xffffff, 200);
        weather_icon((float)cx, (float)y + 60, .5f, w.d[i].code, 1);
        temp_text(F_UI, cx - 32, y + 134, CENTER, w.d[i].hi);
        temp_text(F_SMALL, cx + 30, y + 134, CENTER, w.d[i].lo);
    }
}

// The card's color and picture. 0 if there is no forecast worth showing: then it looks like the others.
int weather_card(int x, int y, int cw, int ch, int in, int alpha) {
    load();
    if (!current()) return 0;
    int c = w.code, snow = (c >= 71 && c <= 77) || c == 85 || c == 86;
    uint32_t sky = c >= 95 ? 0x45456e : snow ? 0x6f8fae : c >= 51 ? 0x3c6089 : c >= 3 ? 0x5b7590 : c == 2 ? 0x3b8fcb : 0x1f8fe3;
    if (!w.day) sky = c >= 3 ? 0x2f3d59 : 0x202c63;
    gfx_round(x + in, y + in, cw - 2 * in, ch - 2 * in, 44, sky, alpha);
    char s[24];
    temp(s, w.now);
    int font = gfx_text_w(F_TITLE, s) > 136 ? F_DATE : F_TITLE, wide = 96 + gfx_text_w(font, s) + 28, left = x + (cw - wide) / 2;
    weather_icon(left + 40, y + 88 + (c > 48 ? -6 : 0), 0.68f, c, w.day);
    temp_text(font, left + 96, y + 88 + gfx_cap(font) / 2, LEFT, w.now);
    const char *say = words(c, w.day), *then = next_change(s);
    gfx_text(F_UI, x + cw / 2, y + 190, CENTER, say, 0xffffff, 255);
    if (then) gfx_text(F_UI, x + cw / 2, y + 234, CENTER, then, 0xffffff, 190);
    else {
        char hi[8], lo[8];
        temp(hi, w.d[0].hi), temp(lo, w.d[0].lo);
        gfx_text(F_UI, x + cw / 2 - 14, y + 234, RIGHT, hi, 0xffffff, 230);
        gfx_text(F_UI, x + cw / 2, y + 234, CENTER, "/", 0xffffff, 130);
        gfx_text(F_UI, x + cw / 2 + 14, y + 234, LEFT, lo, 0xffffff, 170);
    }
    return 1;
}

const App weather_app = {open, touch, draw};
