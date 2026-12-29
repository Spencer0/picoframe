// The lights, against a made-up Hue Bridge: this file includes hue.c whole and answers its requests.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/app.h"
#include "../core/http.h"

static struct { char method[8], url[200], body[80]; int n; } asked;
static char answer[60000];
static int answer_status, answering, down, others;
static int fake_ask(const char *method, const char *url, const Head *heads, int count, const char *body, int len) {
    snprintf(asked.method, sizeof asked.method, "%s", method), snprintf(asked.url, sizeof asked.url, "%s", url);
    snprintf(asked.body, sizeof asked.body, "%.*s", len, body);
    asked.n++, (void)heads, (void)count;
    return ++answering;
}
static int fake_state(int id) { return id != answering || down ? HTTP_FAILED : answer_status ? HTTP_DONE : HTTP_BUSY; }
static int fake_idle(void) { return !others; }
#define http_ask fake_ask
#define http_state fake_state
#define http_idle fake_idle
#define http_body answer
#define http_status answer_status
#include "../core/hue.c"
#undef http_ask

void check(int ok, int line, const char *what);
void shot(const char *dir, const char *name);
#define CHECK(x) check(!!(x), __LINE__, #x)
#define TAP(x, y) (app_touch(DOWN, x, y, now), app_touch(UP, x, y, now))
#define STEP() (now += 50000, app_draw(now))
static uint64_t wait(uint64_t now, int ms) {
    for (; ms > 0; ms -= 50) STEP();
    return now;
}
#define WAIT(ms) (now = wait(now, ms))
#define REPLY(s) (snprintf(answer, sizeof answer, "%s", s), answer_status = 200, STEP(), answer_status = 0)
#define ASKED(m, path) (!strcmp(asked.method, m) && !strcmp(asked.url, "http://_hue._tcp.local/api" path))

static const char *rooms(int living, int all) {
    static char b[2000];
    snprintf(b, sizeof b, "{\"1\":{\"name\":\"Living room\",\"lights\":[\"1\",\"2\"],\"sensors\":[],\"type\":\"Room\",\"state\":{\"all_on\":%s,\"any_on\":%s},\"class\":\"Living room\",\"action\":{\"on\":true,\"bri\":144}},"
             "\"7\":{\"name\":\"Entertainment area 1\",\"type\":\"Entertainment\",\"state\":{\"all_on\":false,\"any_on\":false}},"
             "\"82\":{\"name\":\"Upstairs, all of it and the attic\",\"type\":\"Zone\",\"state\":{\"any_on\":false,\"all_on\":false}}}", all ? "true" : "false", living ? "true" : "false");
    return b;
}
static const char lights[] = "{\"1\":{\"state\":{\"on\":true,\"bri\":254,\"alert\":\"select\",\"reachable\":true},\"type\":\"Extended color light\",\"name\":\"Lamp \\\"A\\\"\"},"
                             "\"12\":{\"state\":{\"on\":true,\"reachable\":false},\"name\":\"Ann\xe2\x80\x99s Hall\"}}";

void test_hue(const char *dir, uint64_t now) {
    // Nobody there, then the bridge, then its button.
    now += 1000000;
    app_start(HUE, now), STEP();
    CHECK(ASKED("POST", "") && !strcmp(asked.body, "{\"devicetype\":\"picoframe#frame\"}"));
    down = 1, STEP();
    CHECK(!*trouble);
    WAIT(3200), STEP();
    CHECK(asked.n == 2 && *trouble);
    shot(dir, "lights_none");
    down = 0, WAIT(3200);
    REPLY("[{\"error\":{\"type\":101,\"address\":\"\",\"description\":\"link button not pressed\"}}]");
    CHECK(met && !*trouble && !us.key[0]);
    STEP(), shot(dir, "lights_button");
    WAIT(1100);
    REPLY("[{\"success\":{\"username\":\"../../x\"}}]"); // that cannot be a key
    CHECK(!us.key[0]);
    WAIT(1100);
    REPLY("[{\"success\":{\"username\":\"abc-DEF123\"}}]");
    CHECK(!strcmp(us.key, "abc-DEF123"));
    STEP();
    CHECK(ASKED("GET", "/abc-DEF123/groups"));
    REPLY(rooms(1, 0)), STEP();
    CHECK(ASKED("GET", "/abc-DEF123/lights") && !have);
    REPLY(lights), STEP();
    CHECK(have && count[0] == 2 && things[0][0].on && things[0][0].some && things[0][1].id == 82);
    CHECK(count[1] == 2 && things[1][1].id == 12 && !strcmp(things[1][1].name, "Ann's Hall") && !things[1][1].there && !strcmp(things[1][0].name, "Lamp \"A\""));
    shot(dir, "lights_rooms");

    // A tap shows at once and is sent. An answer from before the tap does not undo it.
    WAIT(3100);
    CHECK(ASKED("GET", "/abc-DEF123/groups"));
    TAP(200, 200);
    CHECK(app_draw(now) == 1 && !things[0][0].on);
    REPLY(rooms(1, 0));
    CHECK(!things[0][0].on);
    WAIT(800);
    CHECK(ASKED("PUT", "/abc-DEF123/groups/1/action") && !strcmp(asked.body, "{\"on\":false}"));
    TAP(200, 200), TAP(600, 200); // both on, while that is on its way
    CHECK(nwants == 3);
    REPLY("[{\"success\":{\"/groups/1/action/on\":false}}]");
    WAIT(800);
    CHECK(ASKED("PUT", "/abc-DEF123/groups/1/action") && !strcmp(asked.body, "{\"on\":true}"));
    others = 1, app_start(HOME, now), REPLY("[{\"success\":{}}]"); // leaving: the rest still goes, once nobody else is fetching
    int n = asked.n;
    WAIT(1000);
    CHECK(asked.n == n && nwants == 1);
    others = 0, STEP();
    CHECK(ASKED("PUT", "/abc-DEF123/groups/82/action"));
    REPLY("[{\"success\":{}}]"), WAIT(10000);
    CHECK(!nwants && asked.n == n + 1); // and then it is quiet

    app_start(HUE, now), STEP(), REPLY(rooms(1, 1)), STEP(), REPLY(lights), STEP();
    CHECK(things[0][0].on && !things[0][0].some);
    TAP(1100, 60), STEP(); // the lights themselves
    shot(dir, "lights_lights");
    TAP(200, 200), STEP();
    CHECK(ASKED("PUT", "/abc-DEF123/lights/1/state") && !strcmp(asked.body, "{\"on\":false}"));
    down = 1, STEP(), WAIT(2000), down = 0; // tried three times, then given up
    CHECK(!nwants && *trouble);
    WAIT(3000), REPLY(rooms(1, 1)), STEP(), REPLY(lights), STEP();
    CHECK(!*trouble && things[1][0].on);
    TAP(560, 60), STEP();
    CHECK(ASKED("PUT", "/abc-DEF123/groups/0/action") && !strcmp(asked.body, "{\"on\":false}") && !any_on() && !things[0][0].on);
    REPLY("[{\"success\":{}}]"), STEP();

    // A partial picture is the same as a whole one.
    static uint32_t was[1280 * 800];
    for (int i = 0; i < 40; i++) {
        static const short xs[] = {200, 600, 560, 900, 1100}, ys[] = {200, 200, 60, 60, 60};
        app_touch(i & 1 ? UP : DOWN, xs[i / 2 % 5], ys[i / 2 % 5], now);
        for (int k = 0; k < 8; k++) app_draw(now);
        memcpy(was, gfx_px, sizeof was);
        app_redraw(), app_draw(now);
        CHECK(!memcmp(was, gfx_px, sizeof was));
    }

    // Many lights, then damaged answers: nothing may be read or written past the end.
    int k = snprintf(answer, sizeof answer, "{");
    for (int i = 1; i < 90; i++) k += snprintf(answer + k, 200, "%s\"%d\":{\"name\":\"Light %d\",\"state\":{\"on\":%s,\"reachable\":true}}", i > 1 ? "," : "", i, i, i % 3 ? "true" : "false");
    snprintf(answer + k, 2, "}");
    read_things(1, answer), tab = 1, page = 0, app_redraw(), app_draw(now);
    CHECK(count[1] == MOST);
    app_touch(DOWN, 900, 500, now), app_touch(MOVE, 300, 500, now), app_touch(UP, 300, 500, now), app_draw(now);
    CHECK(page == 1);
    shot(dir, "lights_many");
    static const char *const bits[] = {"[", "]", "{", "}", "\"", "\\", ":", ",", "\"1\":", "\"name\":\"", "\"state\":", "{\"on\":true}", "99999999999", "\"error\":", "\\u20", " "};
    for (int round = 0; round < 3000; round++) {
        k = snprintf(answer, sizeof answer, round & 1 ? "{\"1\":{" : "[{");
        for (int i = rand() % 200; i > 0; i--) k += snprintf(answer + k, 40, "%s", bits[rand() % 16]);
        read_things(round >> 1 & 1, answer), refused(answer);
    }

    // The bridge forgot us: back to the button, and the key is gone.
    nwants = doing = 0, next_at = 0, reading = 0, tapped_at = 0;
    WAIT(100), REPLY("[{\"error\":{\"type\":1,\"address\":\"/groups\",\"description\":\"unauthorized user\"}}]");
    CHECK(!us.key[0] && !have && !met);
    WAIT(3100);
    CHECK(ASKED("POST", ""));
    app_start(HOME, now);
}
