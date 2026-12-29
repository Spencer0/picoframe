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
#define ITEM(t) "<item><guid>1</guid><title>" t "</title><link>https://example.com/a?b&amp;c</link></item>"


void test_news(const char *dir, uint64_t now) {
    // Settings: pick one, and how long to wait.
    app_start(SETTINGS, now), app_draw(now);
    TAP(600, 66), app_draw(now), shot(dir, "settings_saver_off");
    TAP(1110, 620), CHECK(!saver_on()); // there is nothing to show
    TAP(1050, 300), CHECK(saver_which(-1) == SAVER_NEWS);
    TAP(140, 620), CHECK(saver_minutes(0) == 1);
    app_draw(now), shot(dir, "settings_saver");
    TAP(640, 300), CHECK(saver_which(-1) == SAVER_WEATHER);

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
    tell(4, now), STEP(9), STEP(.02), app_redraw(), app_draw(now), shot(dir, "saver_news_long");
    for (int m = 0; m < 5; m++) news_anchor(130 + m * 250, 300, 1, m, m == 1, 0, 0);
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
    saver_which(SAVER_OFF), request = 0, stories = 0, answer_status = 0;
    app_start(HOME, now), app_draw(now);
}
