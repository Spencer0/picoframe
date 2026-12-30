// The headlines and the screensaver, against made-up feeds: this file includes news.c whole and answers it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/app.h"
#include "../core/http.h"

static struct { char url[300]; int n; } asked;
static char answer[60000];
static int answer_status, answer_size, answering, down;
static int fake_get(const char *url) { return snprintf(asked.url, sizeof asked.url, "%s", url), asked.n++, ++answering; }
static int fake_state(int id) { return id != answering || down ? HTTP_FAILED : answer_status ? HTTP_DONE : HTTP_BUSY; }
static int fake_idle(void) { return 1; }
#define http_get fake_get
#define http_state fake_state
#define http_idle fake_idle
#define http_body answer
#define http_size answer_size
#define http_status answer_status
#include "../core/news.c"

void check(int ok, int line, const char *what);
void shot(const char *dir, const char *name);
#define CHECK(x) check(!!(x), __LINE__, #x)
#define TAP(x, y) (app_touch(DOWN, x, y, now), app_touch(UP, x, y, now))
#define STEP(s) (now += (uint64_t)((s) * 1000000.0), app_draw(now))
#define REPLY(st, ...) (answer_size = snprintf(answer, sizeof answer, __VA_ARGS__), answer_status = st, STEP(.02), answer_status = 0)
#define ALERT(kind, group, rank, road, way, text, day, lat, lon) "{\"attributes\":{\"EventCategoryDescription\":\"" kind "\",\"EventCategoryTypeDescription\":\"" group "\",\"EventPriorityID\":" rank ",\"Road\":\"" road "\"," \
    "\"RoadDirection\":\"" way "\",\"HeadlineMessage\":\"" text "\",\"LastModifiedDate\":" day "000000},\"geometry\":{\"x\":" lon ",\"y\":" lat "}}"
#define ITEM(t) "<item><guid>1</guid><title>" t "</title><link>https://example.com/a?b&amp;c</link></item>"


extern uint32_t host_utc;
Clock *host_clock(void);

// Who is in the chair, the forecast and the traffic.
static uint64_t segments(const char *dir, uint64_t now) {
    Clock *c = host_clock(), was = *c;
    int seen = 0, last = -2;
    *c = (Clock){2026, 11, 28, 1, 5, 59, 0, 0};
    CHECK(news_who(c) == -1);
    for (int day = 28; day < 32; day++) for (c->mday = day, c->hour = 6; c->hour < 22; c->hour++) {
        int here = news_who(c);
        CHECK(here >= 0 && here < ANCHORS && (here != last) == (c->hour % 3 == 0));
        seen |= 1 << here, last = here;
    }
    CHECK(seen == 255 && news_who(c) == -1);
    c->year = 2027, c->mon = 0, c->mday = 1, c->hour = 6; // the turn goes on over the new year
    CHECK(news_who(c) == (last + 1) % ANCHORS);
    for (int i = 0; i < ANCHORS; i++) {
        if (i % 4 == 0) gfx_clip(0, 0, W, H), gfx_gradient(0x0b1a45, 0x1b57a0);
        gfx_clip(i % 4 * 320, 0, i % 4 * 320 + 320, H);
        news_anchor(i, 160 + (float)(i % 4) * 320, 300, .9f, i % 5, 0, 0, 0);
        gfx_clip(0, 0, W, H);
        if (i % 4 == 3) shot(dir, i == 3 ? "anchors_1" : "anchors_2");
    }

    // The roads: near ones only, trouble first, without tags and stale news.
    app_line("WX 1798496100 70 64 24 6 2 1  8 70 2 1  9 70 1 1  10 70 0 1  11 70 0 1  12 70 61 1  13 70 61 1  14 70 3 1  15 70 3 1  16 70 3 1  17 70 3 0  18 70 3 0  19 70 3 0"
             "  1 82 61 2 10  2 80 60 61 80  3 71 55 3 20  4 68 50 0 0  5 70 51 71 30  6 72 52 95 40 Town");
    host_utc = 1798496400;
    CHECK(!in_washington() && !traffic(0, now)); // no place: no roads
    CHECK(weather_place("40.7 -74.0 Far Away") && !in_washington());
    CHECK(weather_place("47.658 -117.426 Town") && in_washington() && away(47658, -117426) == 0 && away(47758, -117426) == 11 && away(47658, -117326) == 7);
    roads_at = 0, next_at = now + 1200000000, request = 0, feed = 0;
    poll(now);
    CHECK(roads_asked && strstr(asked.url, "wsdot") && !strstr(asked.url, "47.6") && !strstr(asked.url, "117")); // it does not say where we are
    answer_status = 200, answer_size = snprintf(answer, sizeof answer, "{\"features\":[" ALERT("Special Event", "Incident", "3", "I-90", "Westbound", "The ramp will close from 9 p.m. ?-\\\" 5 a.m., Dec. 29. Read <a href=\\\"https://x.y/\\\">more</a> here.", "1798490", "47.66", "-117.40")
        "," ALERT("Rest Area", "Maintenance", "1", "I-90", "Westbound", "Open again.", "1798490", "47.66", "-117.40") "," ALERT("Construction", "Construction", "1", "SR 1", "", "Far away.", "1798490", "46.0", "-122.40")
        "," ALERT("Collision", "Incident", "2", "US 2", "Both Directions", "A crash blocks the left lane.", "1798496", "47.70", "-117.45") "," ALERT("Construction", "Construction", "1", "SR 9", "", "Years ago.", "1686860", "47.66", "-117.40") "]}");
    poll(now), answer_status = 0;
    CHECK(roads_came == now && jam_count == 2 && !strcmp(jams[0].from, "US 2") && !strcmp(jams[0].text, "A crash blocks the left lane."));
    CHECK(jams[1].rank >= 1000 && !strcmp(jams[1].from, "I-90 Westbound") && !strcmp(jams[1].text, "The ramp will close from 9 p.m. - 5 a.m., Dec. 29. Read more here."));
    char longer[600] = "";
    while (strlen(longer) < 500) strcat(longer, "Crews close it on Monday, Dec. 28 for some of the work there. ");
    shorter(longer, 240), CHECK(strlen(longer) <= 240 && longer[strlen(longer) - 1] == '.' && !strcmp(longer + strlen(longer) - 6, "there."));

    // The running order, by day and at night.
    for (int night = 0; night < 2; night++) {
        *c = (Clock){2026, 11, 28, 1, night ? 23 : 9, 5, 0, 0};
        got[0] = read_feed(answer, snprintf(answer, sizeof answer, "%s", ITEM("One - A") ITEM("Two - A") ITEM("Three - A")), 0), got[1] = got[2] = got[3] = 0, mix(), news_come = 0;
        roads_at = next_at = now + 2000000000, roads_came = now, answer_status = 0;
        app_start(HOME, now), saver_which(SAVER_NEWS), saver_show(now), app_draw(now);
        char order[40] = "";
        for (int i = 0, k = -1, st = -1; i < 60 * 130 && strlen(order) < 14; i++) {
            STEP(1 / 60.0);
            if (began == now || k < 0) order[strlen(order)] = "HSFT"[kind], (void)st;
            k = kind;
            if (kind == FORECAST && now > ends && now < ends + 20000) shot(dir, night ? "news_night_forecast" : "news_forecast");
            if (kind == TRAFFIC && !jam && now > ends && now < ends + 20000) shot(dir, night ? "news_night_traffic" : "news_traffic");
            if (kind == HELLO && now > ends && now < ends + 20000) shot(dir, night ? "news_night" : "news_hello");
            if (i % 200 == 199) {
                static uint32_t half[W * H];
                for (int n = 0; n < 8; n++) gfx_clip(0, 0, W, H), app_draw(now);
                memcpy(half, gfx_px, sizeof half), app_redraw(), app_draw(now);
                CHECK(!memcmp(half, gfx_px, sizeof half));
            }
        }
        printf("news: order %s\n", order);
        CHECK(!strncmp(order, "HSSSFSSSSTTSSS", 14));
        if (!night) c->hour = 12, c->min = 0, STEP(20), STEP(.02), CHECK(who == news_who(c) && who != -1); // the next one takes over
        saver_awake(now), TAP(600, 400);
    }
    for (int i = 0; i < 3000; i++) { // damaged
        static const char *const bits[] = {"{", "}", "[", "]", "\"features\":", "\"attributes\":{", "\"geometry\":{", "\"HeadlineMessage\":\"", "\"", ",", "\"x\":-117.4", "\"y\":47.6", "<", ">", "word. ", "\\", "-", "99999999999"};
        int k = snprintf(answer, sizeof answer, "{\"features\":[{");
        for (int n = rand() % 200; n > 0; n--) k += snprintf(answer + k, 40, "%s", bits[rand() % 18]);
        read_roads(answer);
    }
    weather_place(""), *c = was, host_utc = 1798000000;
    roads_came = roads_at = next_at = 0, jam_count = 0, stories = request = 0;
    return now;
}

void news_give(int f, const char *text, uint64_t now) { // for show_test.c. Below 0: takes it all away
    request = feed = 0, next_at = roads_at = now + 4000000000;
    if (f < 0) return stories = jam_count = 0, got[0] = got[1] = got[2] = got[3] = 0, roads_came = roads_at = next_at = 0, (void)0;
    if (f == FEEDS) read_roads(text), roads_came = now;
    else got[f] = read_feed(text, (int)strlen(text), f), mix();
}

void test_news(const char *dir, uint64_t now) {
    // Settings: pick one, and how long to wait.
    app_start(SETTINGS, now), app_draw(now);
    TAP(600, 66), app_draw(now), shot(dir, "settings_saver_off");
    TAP(1110, 620), CHECK(!saver_on()); // there is nothing to show
    TAP(790, 300), CHECK(saver_which(-1) == SAVER_NEWS);
    TAP(140, 620), CHECK(saver_minutes(0) == 1);
    app_draw(now), shot(dir, "settings_saver");
    TAP(480, 300), CHECK(saver_which(-1) == SAVER_WEATHER);

    // It starts after a minute, and the touch that ends it does nothing else.
    app_start(HOME, now), STEP(59), CHECK(!saver_on());
    STEP(2), CHECK(saver_on() && app_current() == HOME);
    shot(dir, "saver_weather");
    CHECK(app_draw(now) == 0);
    TAP(182, 350), CHECK(!saver_on());
    CHECK(app_draw(now) == 1 && app_current() == HOME && app_draw(now) == 0);
    TAP(182, 350), STEP(.1), CHECK(app_current() == WEB);
    app_start(CLOCK, now), STEP(200), CHECK(!saver_on());
    app_start(HOME, now), STEP(1), CHECK(!saver_on());
    CHECK(!asked.n);

    // The headlines: four feeds, one after the other, then mixed.
    saver_which(SAVER_NEWS), STEP(61);
    CHECK(saver_on() && asked.n == 1 && strstr(asked.url, "news.google.com"));
    STEP(2), shot(dir, "saver_news_waiting");
    REPLY(200, "<rss><channel><title>Top</title>" ITEM("A storm - floods and all - The Daily Paper") ITEM("Second &amp; last - NPR") "</channel></rss>");
    STEP(.02), CHECK(asked.n == 2 && strstr(asked.url, "bbci"));
    REPLY(200, "<rss><item>\n <title><![CDATA[UK 'can't' say \xe2\x80\x9cno\xe2\x80\x9d to S\xc3\xa3o Paulo\xe2\x80\x99s \xc2\xa3" "5 offer]]></title></item>");
    STEP(.02), REPLY(500, "no");
    STEP(.02), CHECK(asked.n == 4);
    REPLY(200, "<rss>" ITEM("Marlin at 115T&#x2F;s &amp;#39;now&#39;") ITEM("A very long one that goes on and on, about a company that made a thing which does another thing, faster than all of the others that did it before, or so it says on the page that we found") "</rss>");
    CHECK(stories == 5 && !strcmp(list[0].text, "A storm - floods and all") && !strcmp(list[0].from, "The Daily Paper"));
    CHECK(!strcmp(list[1].text, "UK 'can't' say \"no\" to Sao Paulo's GBP 5 offer") && !strcmp(list[1].from, "BBC News"));
    CHECK(!strcmp(list[2].text, "Marlin at 115T/s 'now'") && !strcmp(list[3].text, "Second & last"));
    CHECK(strlen(list[4].text) < TEXT && strstr(list[4].text, "..."));
    CHECK(story == -1 && strstr(now_on.text, "Here are today's headlines."));

    // A feed that does not answer: the others do not wait for it.
    stories = 0, next_at = 0, STEP(.02), REPLY(200, "<rss>" ITEM("First - Paper") "</rss>");
    STEP(.02), STEP(3), CHECK(!stories);
    STEP(2), CHECK(stories == 4 && !strcmp(list[0].text, "First"));
    REPLY(500, ""), STEP(.02), REPLY(500, ""), STEP(.02), REPLY(500, "");
    CHECK(stories == 4 && next_at > now + 1000000000);
    got[0] = read_feed("<item><title>A - B</title></item><item><title>C - D</title></item>", 68, 0), mix();
    CHECK(stories == 5);

    // The show: every story gets its turn, and drawing only what changed gives the whole picture.
    int told = 0, moves = 0, n = asked.n;
    for (int i = 0; i < 60 * 60; i++) {
        moves += STEP(1 / 60.0);
        if (story >= 0) told |= 1 << story;
        if (i == 60 * 7) shot(dir, "saver_news");
        if (i % 600 == 599) {
            static uint32_t was[W * H];
            for (int k = 0; k < 8; k++) gfx_clip(0, 0, W, H), app_draw(now);
            memcpy(was, gfx_px, sizeof was);
            app_redraw(), app_draw(now);
            CHECK(!memcmp(was, gfx_px, sizeof was));
            int l = W, t = H, r = 0, b = 0;
            for (int x = 0; x < W; x++) for (int y = 0; y < H; y++) if (was[(W - 1 - x) * H + y] != gfx_px[(W - 1 - x) * H + y]) l = x < l ? x : l, r = x > r ? x : r, t = y < t ? y : t, b = y > b ? y : b;
            if (r) printf("differs: %d-%d, %d-%d font %d\n", l, r, t, b, words_font);
        }
    }
    CHECK(told == 31 && moves > 3300 && asked.n == n);
    tell(4, now), since = 0, STEP(9), STEP(.02), app_redraw(), app_draw(now), shot(dir, "saver_news_long");
    for (int m = 0; m < 5; m++) news_anchor(3, 130 + m * 250, 300, 1, m, m == 1, 0, 0);
    shot(dir, "anchor_mouths");

    // Twenty minutes later again. Without a connection the old ones stay.
    down = 1, STEP(1200);
    for (int i = 0; i < 12; i++) STEP(.02);
    CHECK(asked.n == n + 4 && stories == 5);
    down = 0;

    // Damaged feeds: nothing may be read or written past the end.
    static const char *const bits[] = {"<item>", "<item", "</item>", "<title>", "</title>", "<![CDATA[", "]]>", "&", "&#", "&#x", ";", "&amp;", "\xe2", "\x80", "\xf0", " - ", "word ", "99999", " "};
    for (int round = 0; round < 3000; round++) {
        int k = 0;
        for (int i = rand() % 200; i > 0; i--) k += snprintf(answer + k, 40, "%s", bits[rand() % 19]);
        answer[k] = 0;
        got[round % FEEDS] = read_feed(answer, k, round % FEEDS);
        for (int i = 0; i < got[round % FEEDS]; i++) if (strlen(fresh[round % FEEDS][i].text) >= TEXT) CHECK(0);
    }
    mix(), tell(0, now), STEP(3);
    TAP(600, 400), CHECK(!saver_on());
    now = segments(dir, now);
    saver_which(SAVER_OFF), request = 0, stories = 0, answer_status = 0;
    app_start(HOME, now), app_draw(now);
}
