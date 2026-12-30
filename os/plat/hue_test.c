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
    snprintf(b, sizeof b, "{\"1\":{\"name\":\"Living room\",\"lights\":[\"1\",\"12\",\"99\"],\"sensors\":[],\"type\":\"Room\",\"state\":{\"all_on\":%s,\"any_on\":%s},\"class\":\"Living room\",\"action\":{\"on\":true,\"bri\":144}},"
             "\"7\":{\"name\":\"Entertainment area 1\",\"type\":\"Entertainment\",\"state\":{\"all_on\":false,\"any_on\":false}},"
             "\"82\":{\"name\":\"Upstairs, all of it and the attic\",\"lights\":[\"1\"],\"type\":\"Zone\",\"state\":{\"any_on\":false,\"all_on\":false}}}", all ? "true" : "false", living ? "true" : "false");
    return b;
}
static const char lights[] = "{\"1\":{\"state\":{\"on\":true,\"bri\":254,\"hue\":8000,\"sat\":140,\"colormode\":\"ct\",\"alert\":\"select\",\"reachable\":true},\"type\":\"Extended color light\",\"name\":\"Lamp \\\"A\\\"\"},"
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
    CHECK(have && count[ROOMS] == 1 && things[0][0].on && things[0][0].some && count[ZONES] == 1 && things[ZONES][0].id == 82);
    CHECK(count[1] == 2 && things[1][1].id == 12 && !strcmp(things[1][1].name, "Ann's Hall") && !things[1][1].there && !strcmp(things[1][0].name, "Lamp \"A\""));
    shot(dir, "lights_rooms");
    CHECK(ASKED("GET", "/abc-DEF123/scenes"));
    REPLY("{\"old-1\":{\"name\":\"Relax\",\"type\":\"GroupScene\",\"group\":\"1\",\"lastupdated\":\"2023-01-01T00:00:00\"},\"new-1\":{\"name\":\"Relax\",\"group\":\"1\",\"lights\":[\"1\"],\"lastupdated\":\"2024-01-01T00:00:00\"},"
          "\"old-2\":{\"name\":\"Relax\",\"group\":\"1\",\"lastupdated\":\"2022-01-01T00:00:00\"},\"a\\/b\":{\"name\":\"Read\",\"group\":\"1\"},\"x\":{\"name\":\"Reading\",\"group\":\"1\"},\"y\":{\"name\":\"Rest\",\"type\":\"LightScene\"}}");
    CHECK(scene_count == 1 && scenes[0].room == 1 && scenes[0].mood == 1 && !strcmp(scenes[0].id, "new-1"));

    // A tap shows at once and is sent. An answer from before the tap does not undo it.
    WAIT(3100);
    CHECK(ASKED("GET", "/abc-DEF123/groups"));
    TAP(200, 200);
    CHECK(app_draw(now) == 1 && !things[0][0].on);
    REPLY(rooms(1, 0));
    CHECK(!things[0][0].on);
    WAIT(800);
    CHECK(ASKED("PUT", "/abc-DEF123/groups/1/action") && !strcmp(asked.body, "{\"on\":false}"));
    TAP(200, 200), TAP(1100, 60), TAP(200, 200), STEP(); // the room on, then its zone off, while that is on its way
    CHECK(tab == ZONES && nwants == 3 && !things[ZONES][0].on && things[0][0].some && !things[1][0].on);
    shot(dir, "lights_zones");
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
    REPLY("{}"); // no scenes this time
    CHECK(!scene_count);
    TAP(900, 60), STEP(); // the lights themselves
    shot(dir, "lights_lights");
    TAP(200, 200), STEP();
    CHECK(ASKED("PUT", "/abc-DEF123/lights/1/state") && !strcmp(asked.body, "{\"on\":false}"));
    down = 1, STEP(), WAIT(2000), down = 0; // tried three times, then given up
    CHECK(!nwants && *trouble);
    WAIT(3000), REPLY(rooms(1, 1)), STEP(), REPLY(lights), STEP();
    CHECK(!*trouble && things[1][0].on);
    TAP(430, 60), STEP();
    CHECK(ASKED("PUT", "/abc-DEF123/groups/0/action") && !strcmp(asked.body, "{\"on\":false}") && !any_on() && !things[0][0].on);
    REPLY("[{\"success\":{}}]"), STEP();

    // A partial picture is the same as a whole one.
    static uint32_t was[1280 * 800];
    for (int i = 0; i < 40; i++) {
        static const short xs[] = {200, 600, 430, 900, 1100}, ys[] = {200, 200, 60, 60, 60};
        app_touch(i & 1 ? UP : DOWN, xs[i / 2 % 5], ys[i / 2 % 5], now);
        for (int k = 0; k < 8; k++) app_draw(now);
        memcpy(was, gfx_px, sizeof was);
        app_redraw(), app_draw(now);
        CHECK(!memcmp(was, gfx_px, sizeof was));
    }

    // One room by itself: dimmed while the finger moves, but not faster than a room can follow. Then a color.
    tab = page = nwants = doing = 0, tapped_at = 0;
    WAIT(3100), REPLY(rooms(1, 1)), STEP(), REPLY(lights), STEP(), WAIT(3100), REPLY(rooms(1, 1)), STEP(), REPLY(lights), STEP();
    CHECK(things[0][0].in[1] == 12 && percent(&things[0][0], 0) == 100 && color_of(&things[0][0], 0) == -1 && can(&things[0][0], 0) == (DIMS | COLORS));
    app_touch(DOWN, 80, 200, now), WAIT(700), app_touch(UP, 80, 200, now), STEP();
    CHECK(one_id == 1 && the_one() == &things[0][0]);
    shot(dir, "lights_one");
    n = asked.n;
    app_touch(DOWN, 1000, 270, now);
    for (int i = 0; i < 20; i++) {
        app_touch(MOVE, 1000 - i * 20, 270, now), answer_status = 200, snprintf(answer, sizeof answer, "[{\"success\":{}}]"), STEP(), answer_status = 0;
        memcpy(was, gfx_px, sizeof was);
        for (int k = 0; k < 4; k++) app_draw(now);
        memcpy(was, gfx_px, sizeof was), app_redraw(), app_draw(now);
        CHECK(!memcmp(was, gfx_px, sizeof was));
    }
    app_touch(UP, 640, 270, now);
    CHECK(asked.n - n >= 2 && asked.n - n <= 4 && percent(&things[0][0], 0) == 50 && things[1][0].bri == 127);
    answer_status = 200, WAIT(1000), answer_status = 0;
    CHECK(!strcmp(asked.method, "PUT") || !nwants);
    TAP(40 + 5 * 152 + 60, 640);
    CHECK(color_of(&things[0][0], 0) == 5);
    doing = 0, next_at = 0, WAIT(500);
    CHECK(ASKED("PUT", "/abc-DEF123/groups/1/action") && !strcmp(asked.body, "{\"on\":true,\"hue\":46000,\"sat\":254}"));
    shot(dir, "lights_blue");
    // The favorites: the room's own scene, or without one what Hue means by it. They replace what was not sent yet.
    REPLY("[{\"success\":{}}]"), nwants = 0, WAIT(500);
    scene_count = 1, scenes[0].room = 1, scenes[0].mood = 1, strcpy(scenes[0].id, "new-1"), doing = nwants = 0, next_at = 0;
    app_touch(DOWN, 1000, 270, now), app_touch(UP, 1000, 270, now), TAP(640, 420), WAIT(500);
    CHECK(ASKED("PUT", "/abc-DEF123/groups/1/action") && !strcmp(asked.body, "{\"scene\":\"new-1\"}") && nwants == 1 && color_of(&things[0][0], 0) == -1);
    TAP(200, 420), REPLY("[{\"success\":{}}]"), WAIT(500);
    CHECK(!strcmp(asked.body, "{\"on\":true,\"bri\":254,\"ct\":346}"));
    TAP(1000, 420), TAP(100, 640); // Rest, and then red: both go, in that order
    REPLY("[{\"success\":{}}]"), WAIT(500);
    CHECK(!strcmp(asked.body, "{\"on\":true,\"bri\":60,\"ct\":500}"));
    REPLY("[{\"success\":{}}]"), WAIT(500);
    CHECK(!strcmp(asked.body, "{\"on\":true,\"hue\":0,\"sat\":254}") && nwants == 1);
    app_touch(DOWN, 20, 270, now), app_touch(UP, 20, 270, now); // as dim as it goes is still on
    CHECK(things[1][0].bri == 1 && percent(&things[0][0], 0) == 1);
    TAP(830, 60); // off: nothing about brightness goes with that
    REPLY("[{\"success\":{}}]"), WAIT(500);
    CHECK(!strcmp(asked.body, "{\"on\":false}"));
    TAP(1100, 60), STEP();
    CHECK(!one_id);
    app_touch(DOWN, 300, 200, now), WAIT(700); // holding a tile opens it too, and does not switch it
    CHECK(one_id == 1 && nwants <= 1);
    app_touch(UP, 300, 200, now);
    CHECK(one_id == 1 && !things[0][0].on);
    TAP(1100, 60), tab = 1, app_touch(DOWN, 500, 180, now), WAIT(700), app_touch(UP, 500, 180, now), STEP();
    CHECK(one_id == 12), shot(dir, "lights_plug"); // no dimming
    TAP(600, 270), TAP(600, 640);
    CHECK(one_id == 12 && !things[1][1].bri);
    one_id = 5555, app_redraw(), app_draw(now); // gone from the bridge: back to the list
    CHECK(!the_one());
    one_id = 0;

    // Sliding on a tile: brighter or darker by as much as the finger moves, sent no faster than the bridge can follow, and it never switches off.
    tab = ROOMS, page = 0, app_redraw(), app_draw(now), answer_status = 200, snprintf(answer, sizeof answer, "[]"), WAIT(2000), answer_status = 0;
    doing = nwants = 0, next_at = now + 60000000;
    set(&things[0][0], 0, 1, 127, -1, -1, now), nwants = 0, app_redraw(), app_draw(now);
    app_touch(DOWN, 200, 200, now), app_touch(MOVE, 210, 203, now);
    CHECK(percent(&things[0][0], 0) == 50 && !nwants); // a finger is never quite still
    for (int i = 0; i <= 10; i++) {
        app_touch(MOVE, 216 + i * 10, 200 + i, now);
        for (int k = 0; k < 8; k++) app_draw(now);
        memcpy(was, gfx_px, sizeof was), app_redraw(), app_draw(now);
        CHECK(!memcmp(was, gfx_px, sizeof was));
    }
    CHECK(percent(&things[0][0], 0) == 50 + 100 * 100 / TW && nwants == 1 && wants[0].bri == things[1][0].bri && !one_id);
    shot(dir, "lights_sliding");
    app_touch(MOVE, 1200, 700, now), CHECK(percent(&things[0][0], 0) == 100); // also away from the tile
    app_touch(MOVE, 0, 200, now), CHECK(things[0][0].on && percent(&things[0][0], 0) < 5);
    now += 2000000, app_draw(now), CHECK(!one_id); // sliding is not holding
    app_touch(UP, 0, 200, now), CHECK(things[0][0].on && held == NOTHING);
    set(&things[0][0], 0, 0, -1, -1, -1, now), app_touch(DOWN, 200, 200, now), app_touch(MOVE, 300, 200, now), app_touch(UP, 300, 200, now);
    CHECK(things[0][0].on && things[ZONES][0].on && percent(&things[0][0], 0) == 21); // off counts as 0
    tab = LIGHTS, nwants = 0, app_touch(DOWN, 500, 200, now), app_touch(MOVE, 620, 200, now), app_touch(UP, 620, 200, now);
    CHECK(!nwants); // no dimming that one
    next_at = 0;

    // Many lights, then damaged answers: nothing may be read or written past the end.
    int k = snprintf(answer, sizeof answer, "{");
    for (int i = 1; i < 90; i++) k += snprintf(answer + k, 200, "%s\"%d\":{\"name\":\"Light %d\",\"state\":{\"on\":%s,\"reachable\":true}}", i > 1 ? "," : "", i, i, i % 3 ? "true" : "false");
    snprintf(answer + k, 2, "}");
    read_things(1, answer), tab = 1, page = 0, app_redraw(), app_draw(now);
    CHECK(count[1] == MOST);
    app_touch(DOWN, 900, 600, now), app_touch(MOVE, 900, 300, now), app_touch(UP, 900, 300, now), app_draw(now);
    CHECK(page == 1);
    TAP(640, 780), CHECK(page == 2), app_draw(now);
    shot(dir, "lights_many");
    static const char *const bits[] = {"[", "]", "{", "}", "\"", "\\", ":", ",", "\"1\":", "\"name\":\"", "\"state\":", "{\"on\":true}", "99999999999", "\"error\":", "\\u20", " "};
    for (int round = 0; round < 3000; round++) {
        k = snprintf(answer, sizeof answer, round & 1 ? "{\"1\":{" : "[{");
        for (int i = rand() % 200; i > 0; i--) k += snprintf(answer + k, 40, "%s", bits[rand() % 16]);
        read_things(round >> 1 & 1, answer), refused(answer), read_scenes(answer);
    }

    // The bridge forgot us: back to the button, and the key is gone.
    nwants = doing = 0, next_at = 0, reading = 0, tapped_at = 0;
    WAIT(100), REPLY("[{\"error\":{\"type\":1,\"address\":\"/groups\",\"description\":\"unauthorized user\"}}]");
    CHECK(!us.key[0] && !have && !met);
    WAIT(3100);
    CHECK(ASKED("POST", ""));
    app_start(HOME, now);
}
