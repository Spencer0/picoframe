// The whole show, from beginning to end: this file includes show.c whole. With SHOW_DATA set to a folder with
// goog, bbc, npr, all.json, shore.json, lakes.json and roads.json in it, those are shown instead of made-up ones.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/app.h"
#include "../core/http.h"

static char answer[400000];
static int answer_status, answering;
static int fake_get(const char *url) { return (void)url, ++answering; }
static int fake_state(int id) { return id != answering ? HTTP_FAILED : answer_status ? HTTP_DONE : HTTP_BUSY; }
static int fake_idle(void) { return 1; }
#define http_get fake_get
#define http_state fake_state
#define http_idle fake_idle
#define http_body answer
#define http_status answer_status
static int looked;
#define HAS_COUNT looked
#include "../core/show.c"

void check(int ok, int line, const char *what);
void shot_of(const char *dir, const char *name);
void news_give(int feed, const char *xml, uint64_t now); // in news_test.c. Feed 4: the roads
Clock *host_clock(void);
extern uint32_t host_utc;
#define CHECK(x) check(!!(x), __LINE__, #x)

static const char *file(const char *name, const char *otherwise) {
    char path[400];
    const char *dir = getenv("SHOW_DATA");
    if (!dir) return otherwise;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return otherwise;
    static char b[400000];
    b[fread(b, 1, sizeof b - 1, f)] = 0;
    return fclose(f), b;
}
#define ITEM(t, d) "<item><title>" t "</title><description>" d "</description></item>"

void test_show(const char *dir, uint64_t now) {
    static const char *const names[KINDS] = {"title", "hello", "tease", "top", "outside", "forecast", "quick", "roads", "world", "finally", "goodbye"};
    Clock *c = host_clock(), was = *c;
    CHECK(has("The Cuban army", "cuba") && !has("Scuba diving", "cuba") && has("in the UK today", "uk.") && !has("Ukulele", "uk.") && has("The UK", "uk."));
    CHECK(alike("Cuba says shipyard strike was illegal", "Shipyard in Havana hit by strike") && !alike("One thing", "Another thing entirely"));
    // Never the same two at the desk, or one of them outside.
    for (run = 0; run < 2; run++) for (c->hour = 6; c->hour < 22; c->hour++) on_duty(), CHECK(cast_of[0] != cast_of[1] && cast_of[1] != cast_of[2] && cast_of[0] != cast_of[2] && (after < 0) == (c->hour >= 21));
    run = 0;
    app_line("WX 1798496100 47 44 80 6 61 1  8 47 61 1  9 47 61 1  10 48 0 1  11 49 0 1  12 50 61 1  13 50 61 1  14 50 3 1  15 49 3 1  16 48 3 1  17 47 3 0  18 47 3 0  19 46 3 0"
             "  1 50 41 61 80  2 48 40 61 80  3 47 35 3 20  4 45 34 0 0  5 44 36 71 30  6 46 38 95 40 Town");
    host_utc = 1798496400;
    weather_place(getenv("SHOW_PLACE") ? getenv("SHOW_PLACE") : "47.658 -117.426 Town");
    news_give(1, file("bbc", ITEM("Paris opens a museum for clocks", "It has more than nine thousand of them, and all of them tell a different time.") ITEM("Tokyo trains run early", "The railway says sorry for that.") ITEM("Kenya plants a forest", "Schools take part.") ITEM("Minister resigns after vote", "Parliament had lost its patience.")), now);
    news_give(2, file("npr", ITEM("A dog that paints finds a friend", "The two share a garden and a brush, says the family.") ITEM("Senators argue over a bridge", "It is short, and it is expensive.") ITEM("New telescope sees a small moon", "It was behind the large one.")), now);
    news_give(0, file("goog", ITEM("Bank raises its interest rate - The Paper", "") ITEM("Rain expected all week long - Weather Daily", "") ITEM("Court hears the case of the missing cake - The Paper", "") ITEM("Team wins the cup in extra time - Sports Daily", "")), now);
    news_give(4, file("all.json", "{\"features\":[{\"attributes\":{\"EventCategoryTypeDescription\":\"Incident\",\"EventPriorityID\":2,\"Road\":\"US 2\",\"HeadlineMessage\":\"A crash blocks the left lane.\",\"LastModifiedDate\":1798496000000},\"geometry\":{\"x\":-117.45,\"y\":47.70}}]}"), now);
    npoints = npaths = map_step = map_painted = 0;
    read_shapes(file("shore.json", "{\"features\":[{\"attributes\":{},\"geometry\":{\"rings\":[[[-117.6,47.5],[-117.5,47.5],[-117.5,47.8],[-117.6,47.5]]]}}]}"), 1);
    read_shapes(file("lakes.json", "{}"), 1);
    read_shapes(file("roads.json", "{\"features\":[{\"attributes\":{\"RT_TYPEA\":\"IS\",\"StateRouteNumber\":\"090\"},\"geometry\":{\"paths\":[[[-118,47.6],[-117.4,47.66],[-117,47.7]],[[-117.4,47.6],[-117.41,47.8]]]}}]}"), 0);
    CHECK(npaths >= 3 && npoints >= 9 && paths[npaths - 1].kind != WATER);
    map_step = 3;

    for (int part = 0; part < 3; part++) { // in the morning, in the evening, at night
        *c = (Clock){2026, 11, 28, 1, part == 0 ? 9 : part == 1 ? 18 : 23, 5, 0, 0};
        run = part;
        app_start(HOME, now), saver_which(SAVER_SHOW), saver_show(now), app_draw(now);
        int total = show_minutes(), kinds = 0;
        printf("show: %d shots, %d s\n", shot_count, total / 1000);
        CHECK(shot_count >= 14 && shot_count < 40 && total > 150000 && total < 360000);
        for (int last = -1, count = shot_count, first = run; run == first && count == shot_count;) {
            now += 33000, app_draw(now);
            for (int k = 0; k < 6; k++) app_draw(now);
            if (cur != last) last = cur, kinds |= 1 << shots[cur].kind;
            uint64_t in = now - shot_at, half = (uint64_t)shots[cur].len * 1000 * 62 / 100;
            if (in >= half && in < half + 33000) {
                static uint32_t half_[W * H];
                char name[60];
                for (int k = 0; k < 10; k++) gfx_clip(0, 0, W, H), app_draw(now);
                memcpy(half_, gfx_px, sizeof half_), app_redraw(), app_draw(now);
                int same = !memcmp(half_, gfx_px, sizeof half_);
                if (!same) {
                    int l = W, t = H, r = 0, b = 0;
                    for (int x = 0; x < W; x++) for (int y = 0; y < H; y++) if (half_[(W - 1 - x) * H + y] != gfx_px[(W - 1 - x) * H + y]) l = x < l ? x : l, r = x > r ? x : r, t = y < t ? y : t, b = y > b ? y : b;
                    printf("show: %s differs %d-%d, %d-%d\n", names[shots[cur].kind], l, r, t, b);
                }
                CHECK(same);
                if (part < 2 || shots[cur].kind == HELLO || shots[cur].kind == OUTSIDE) snprintf(name, sizeof name, "show%d_%02d_%s", part, cur, names[shots[cur].kind]), shot_of(dir, name);
            }
            if (part == 0 && cur == 3 && in > 200000 && in < 233000) shot_of(dir, "show_wipe");
        }
        CHECK((kinds | 1 << ROADS | 1 << WORLD) == (1 << KINDS) - 1);
        app_touch(DOWN, 600, 400, now), app_touch(UP, 600, 400, now), CHECK(!saver_on());
    }
    // The news come during the greeting: the rest of the show has them.
    news_give(-1, "", now), app_start(HOME, now), saver_show(now), app_draw(now);
    int without = show_minutes();
    for (int i = 0; i < 180; i++) now += 33000, app_draw(now);
    CHECK(cur == 1 && shots[cur].kind == HELLO && !npicked);
    news_give(1, ITEM("Paris opens a museum for clocks", "It has many.") ITEM("Tokyo trains run early", "The railway says sorry."), now);
    for (int i = 0; i < 40; i++) now += 33000, app_draw(now);
    CHECK(cur == 1 && npicked == 2 && show_minutes() > without + 30000);
    for (int i = 0; i < 150; i++) now += 33000, app_draw(now);
    CHECK(shots[cur].kind == TEASE);
    app_touch(DOWN, 600, 400, now), app_touch(UP, 600, 400, now), CHECK(!saver_on());
    // Many stories: choosing took the frame three seconds once. And a long text stays in its place.
    static char many[60000];
    static const char *const word[] = {"garden", "senators", "market", "whales", "tokyo", "rocket", "museum", "storm", "coach", "judge", "paris", "software", "doctor", "bridge", "music"};
    int at = 0;
    for (int i = 0; i < 60; i++) {
        char w[4][8];
        for (int k = 0; k < 4; k++) for (int q = 0; q < 8; q++) w[k][q] = q < 7 ? (char)('a' + rand() % 26) : 0;
        at += sprintf(many + at, "<item><title>%s %s %s %s</title><description>The %s of %s has a long story to tell, longer than the one before it, and it goes on.</description></item>", w[0], word[i % 15], w[1], w[2], word[i * 2 % 15], w[3]);
    }
    for (int f = 0; f < 3; f++) news_give(f, many, now);
    int n;
    news_stories(&n), looked = 0, write_show();
    printf("show: %d stories, %d picked, %d searches\n", n, npicked, looked);
    CHECK(npicked >= 8 && looked < 900 * n);
    looked = 0, write_show(), CHECK(looked < 500 * n);
    const char *alert = "On SR 520 eastbound from the bridge to 108th Avenue there is a collision that blocks the two right lanes. The Incident Response Team and the State Patrol are on the scene. Expect long delays, use another road, and look out for people who walk on the road beside it";
    CHECK(height(F_UI, 920, alert) > 3 && height(F_UI, 920, fit(F_UI, 920, 3, alert)) <= 3 && strstr(fit(F_UI, 920, 3, alert), "scene."));
    CHECK(height(F_UI, 300, fit(F_UI, 300, 2, "one very long line without any end to it that goes on and on and on")) == 2);
    CHECK(!strcmp(fit(F_UI, 920, 3, "Short."), "Short."));
    {
        static char j[1000];
        snprintf(j, sizeof j, "{\"features\":[{\"attributes\":{\"EventCategoryTypeDescription\":\"Incident\",\"EventPriorityID\":2,\"Road\":\"US 2\",\"HeadlineMessage\":\"%s\",\"LastModifiedDate\":1798496000000},\"geometry\":{\"x\":-117.45,\"y\":47.70}}]}", alert);
        weather_place("47.658 -117.426 Town"), news_give(4, j, now), app_start(HOME, now), saver_show(now);
        while (shots[cur].kind != ROADS) cur++;
        begin(now), app_draw(now += 33000), app_draw(now += 500000), shot_of(dir, "show_long_alert");
        app_touch(DOWN, 600, 400, now), app_touch(UP, 600, 400, now);
    }
    static const char *const bits[] = {"{", "}", "[", "]", "[[", "]]", "\"features\":[", "\"geometry\":{", "\"rings\":[[[", "\"paths\":[[[", "-117.4", ",", "47.6", "\"", "99999999", "\"attributes\":{"};
    for (int i = 0; i < 3000; i++) { // damaged: nothing may be read or written past the end
        int k = snprintf(answer, sizeof answer, "{\"features\":[{");
        for (int n = rand() % 200; n > 0; n--) k += snprintf(answer + k, 40, "%s", bits[rand() % 16]);
        read_shapes(answer, i & 1), i % 200 ? (void)0 : paint_map();
    }
    npoints = npaths = map_step = map_painted = 0;
    news_give(-1, "", now), saver_which(SAVER_OFF), weather_place(""), *c = was, host_utc = 1798000000;
    app_start(HOME, now), app_draw(now);
}
