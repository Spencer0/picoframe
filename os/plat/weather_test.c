// The frame's own forecast, against a made-up Open-Meteo: this file includes weather.c whole and answers it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/app.h"
#include "../core/http.h"

static struct { char url[600]; int n; } asked;
static char answer[60000];
static int answer_status, answering, down, others;
static int fake_get(const char *url) { return snprintf(asked.url, sizeof asked.url, "%s", url), asked.n++, ++answering; }
static int fake_state(int id) { return id != answering || down ? HTTP_FAILED : answer_status ? HTTP_DONE : HTTP_BUSY; }
static int fake_idle(void) { return !others; }
#define http_get fake_get
#define http_state fake_state
#define http_idle fake_idle
#define http_body answer
#define http_status answer_status
#include "../core/weather.c"

void check(int ok, int line, const char *what);
void shot(const char *dir, const char *name);
extern uint32_t host_utc;
extern int host_zone;
#define CHECK(x) check(!!(x), __LINE__, #x)
#define STEP(s) (now += (uint64_t)((s) * 1000000.0), app_draw(now))
#define REPLY(st) (answer_status = st, STEP(.01), answer_status = 0)

static char *list(char *p, const char *name, int n, double from, double by, int whole) {
    p += sprintf(p, ",\"%s\":[", name);
    for (int i = 0; i < n; i++) p += sprintf(p, whole ? "%s%.0f" : "%s%.1f", i ? "," : "", from + i * by);
    return p += sprintf(p, "]"), p;
}

static void forecast(uint32_t at, int ahead, int hours) { // the day begins at midnight there
    uint32_t day = (at + (uint32_t)ahead) / 86400 * 86400 - (uint32_t)ahead;
    char *p = answer + sprintf(answer, "{\"latitude\":47.6,\"utc_offset_seconds\":%d,\"timezone\":\"America\\/Los_Angeles\",\"current_units\":{\"time\":\"unixtime\"},"
        "\"current\":{\"time\":%u,\"interval\":900,\"temperature_2m\":-3.5,\"apparent_temperature\":44.4,\"relative_humidity_2m\":86,\"wind_speed_10m\":2.5,\"weather_code\":3,\"is_day\":1},\"hourly\":{\"x\":0", ahead, at);
    p = list(p, "time", hours, day, 3600, 1), p = list(p, "temperature_2m", hours, 20.4, 1, 0), p = list(p, "weather_code", hours, 3, 0, 1), p = list(p, "is_day", hours, 1, 0, 1);
    p += sprintf(p, "},\"daily\":{\"x\":0");
    p = list(p, "time", 6, day, 86400, 1), p = list(p, "temperature_2m_max", 6, 62.2, 1, 0), p = list(p, "temperature_2m_min", 6, -0.4, 0, 0), p = list(p, "weather_code", 6, 61, 0, 1);
    sprintf(p, ",\"precipitation_probability_max\":[null,1,2,3,4,5]}}");
}

void test_weather(const char *dir, uint64_t now) {
    host_utc = 1798565400; // Tuesday 29 December 2026, 9:30 in Seattle
    CHECK(!place.lat[0] && !asked.n && w.valid);
    CHECK(!weather_place("47.6") && !weather_place("47.6 -122.3") && !weather_place("47.6 x Seattle") && !weather_place("47.61234567890 -122.3 Seattle") && !weather_place(""));
    CHECK(weather_place(" 47.60 -122.30 Lake Town") && !strcmp(place.name, "Lake Town"));
    app_start(CODE, now), STEP(1);
    CHECK(!asked.n); // not now
    others = 1, app_start(HOME, now), STEP(1), others = 0;
    CHECK(!asked.n);
    STEP(1);
    CHECK(asked.n == 1 && strstr(asked.url, "forecast?latitude=47.60&longitude=-122.30&timezone=auto&") && strstr(asked.url, "precipitation_probability_max"));
    app_start(WEATHER, now), STEP(.1);
    forecast(1798565400, -28800, 144), REPLY(200);
    CHECK(host_zone == -28800 && !strcmp(w.place, "Lake Town") && w.now == -4 && w.feels == 44 && w.humidity == 86 && w.wind == 3 && w.code == 3);
    CHECK(w.h[0].hour == 9 && w.h[0].temp == 29 && w.h[11].hour == 20 && w.d[0].wday == 2 && w.d[5].wday == 0 && w.d[0].hi == 62 && !w.d[0].lo && !w.d[0].rain && w.d[5].rain == 5);
    STEP(.1), shot(dir, "weather_own");
    app_line("WX 1798496100 70 64 24"), CHECK(w.now == -4);
    STEP(60), app_start(WEATHER, now), STEP(1);
    CHECK(asked.n == 1);
    STEP(1800), STEP(1);
    CHECK(asked.n == 2);
    forecast(1798565400, -25200, 144), REPLY(200); // summer time
    CHECK(host_zone == -25200 && w.h[0].hour == 10);

    // The card on the home screen, in all kinds of weather. New weather redraws only the card.
    static const struct { int code, day, temp, later; const char *name; } kinds[] = {{0, 1, 75, 0, "sun"}, {0, 0, 41, 61, "night"}, {2, 1, 102, 95, "partly"}, {3, 1, 44, 61, "cloud"},
        {45, 1, 39, 0, "fog"}, {63, 1, 48, 3, "rain"}, {73, 1, -12, 73, "snow"}, {95, 0, 60, 2, "storm"}};
    Weather keep = w;
    host_utc = (uint32_t)w.when + 60;
    app_start(HOME, now), app_draw(now);
    for (int i = 0; i < 8; i++) {
        char name[30];
        static uint32_t was[W * H];
        w.code = kinds[i].code, w.day = kinds[i].day, w.now = kinds[i].temp;
        for (int k = 0; k < HOURS; k++) w.h[k].code = k < 5 ? w.code : kinds[i].later, w.h[k].hour = (9 + k) % 24;
        news++;
        CHECK(app_draw(now) == 1 && gfx_right - gfx_left == 285 && app_draw(now) == 0);
        memcpy(was, gfx_px, sizeof was);
        app_redraw(), app_draw(now);
        CHECK(!memcmp(was, gfx_px, sizeof was));
        sprintf(name, "tile_%s", kinds[i].name), shot(dir, name);
    }
    char line[24];
    CHECK(!strcmp(next_change(line), "Dry at 2 PM"));
    w = keep, news++, host_utc += 8 * 3600, next_at = now + 1;
    app_redraw(), app_draw(now), shot(dir, "tile_old");
    CHECK(!weather_card(0, 0, 285, 268, 0, 255));
    host_utc = 1798565400, app_start(WEATHER, now), next_at = now + 1799000000, app_draw(now);

    // No connection, half an answer, and an old forecast.
    Weather good = w;
    host_utc += 5 * 3600, STEP(.1), shot(dir, "weather_old");
    CHECK(hours_old() == 5);
    STEP(1801), down = 1, STEP(.1), down = 0;
    CHECK(failures == 1 && !request);
    int n = asked.n;
    STEP(10), CHECK(asked.n == n);
    STEP(11), CHECK(asked.n == n + 1);
    forecast(1798565400, -28800, 15), REPLY(200); // too few hours
    CHECK(failures == 2 && !memcmp(&good, &w, sizeof w) && host_zone == -25200);
    forecast(1798565400, -28800, 144);
    static char whole[sizeof answer];
    strcpy(whole, answer);
    int len = (int)strlen(whole);
    for (int i = 0; i < len - 20; i += 7) strcpy(answer, whole), answer[i] = 0, CHECK(!read_answer(answer));
    for (int i = 0; i < 4000; i++) { // damaged: nothing may be read or written past the end
        strcpy(answer, whole);
        for (int k = 0; k < 4; k++) answer[rand() % len] = "[]{},\":9-"[rand() % 9];
        read_answer(answer), app_redraw(), i % 100 ? 0 : app_draw(now);
    }
    CHECK(!weather_place("") && !place.lat[0]);
    app_line("WX 1"), host_utc = 1798000000, request = 0;
}
