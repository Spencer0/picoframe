// Asking Claude, against a made-up GitHub: this file includes hub.c whole and answers its requests.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/app.h"
#include "../core/http.h"

static struct { char method[8], url[300], body[1500], auth[220]; int n; } asked;
static char answer[60000];
static int answer_status, answer_size, answering, down;
static int fake_ask(const char *method, const char *url, const Head *heads, int count, const char *body, int len) {
    snprintf(asked.method, sizeof asked.method, "%s", method), snprintf(asked.url, sizeof asked.url, "%s", url);
    snprintf(asked.body, sizeof asked.body, "%.*s", len, body), snprintf(asked.auth, sizeof asked.auth, "%s", heads[0].value);
    asked.n++, (void)count;
    return ++answering;
}
static int fake_state(int id) { return id != answering ? HTTP_FAILED : down ? HTTP_FAILED : answer_status ? HTTP_DONE : HTTP_BUSY; }
static int fake_idle(void) { return 1; }
static char told[4000]; // what the screen was given
static void listen(const char *s) {
    int n = (int)strlen(told);
    snprintf(told + n, sizeof told - (size_t)n, "%s|", s);
    code_line(s);
}
#define code_line listen
#define http_ask fake_ask
#define http_state fake_state
#define http_idle fake_idle
#define http_body answer
#define http_size answer_size
#define http_status answer_status
#include "../core/hub.c"
#undef http_ask

void check(int ok, int line, const char *what);
void shot(const char *dir, const char *name);
extern int ran;
#define CHECK(x) check(!!(x), __LINE__, #x)
#define TAP(x, y) (app_touch(DOWN, x, y, now), app_touch(UP, x, y, now))
#define STEP() (now += 100000, app_draw(now))
#define REPLY(st, ...) (answer_size = snprintf(answer, sizeof answer, __VA_ARGS__), answer_status = st, STEP(), answer_status = 0)
#define BOT(id, text) "{\"url\":\"x\",\"id\":" id ",\"user\":{\"login\":\"github-actions[bot]\",\"id\":1},\"reactions\":{\"a\":[1,{\"b\":\"}\"}]},\"body\":\"" text "\"}"
#define BY(who, id, text) "{\"id\":" id ",\"user\":{\"login\":\"" who "\"},\"body\":\"" text "\"}"

void test_hub(const char *dir, uint64_t now) {
    app_start(CODE, now);
    STEP();
    shot(dir, "code_unconnected");
    TAP(950, 60), STEP();
    CHECK(app_secret()); // the key's screen
    shot(dir, "code_key");
    TAP(60, 60), STEP();
    app_start(CODE, now), STEP();
    CHECK(!app_secret() && !hub_ready() && !asked.n);

    hub_key("github_pat_ABC\n"), STEP();
    CHECK(hub_ready() && !asked.n);
    hub_ask("Say \"hi\" \\ twice"), STEP();
    CHECK(asked.n == 1 && !strcmp(asked.method, "POST") && !strcmp(asked.url, "https://api.github.com/repos/Spencer0/picoframe/issues") && !strcmp(asked.auth, "Bearer github_pat_ABC"));
    CHECK(!strcmp(asked.body, "{\"body\": \"Say \\\"hi\\\" \\\\ twice\", \"title\": \"Frame: Say \\\"hi\\\" \\\\ twice\"}"));
    STEP();
    CHECK(asked.n == 1);
    REPLY(201, "{\"url\":\"\",\"user\":{\"number\":3},\"number\":42,\"x\":[1,2]}");
    CHECK(us.issue == 42 && working);
    for (int i = 0; i < 40; i++) STEP();
    CHECK(asked.n == 1);
    for (int i = 0; i < 20; i++) STEP();
    CHECK(asked.n == 2 && !strcmp(asked.method, "GET") && strstr(asked.url, "/issues/42/comments?per_page=100"));
    ran = 0;
    REPLY(200, "[" BY("stranger", "4000000001", "READY\\nrun mine") "," BOT("4000000002", "Working on it: caf\\u00e9, \\u201cquoted\\u201d\\n- one step") "]");
    CHECK(working && !build && seen == 4000000002);
    CHECK(strstr(told, "|T Working on it: caf?, \"quoted\"|K - one step|") && !strstr(told, "run mine"));
    now += 5000000, STEP(), STEP();
    CHECK(asked.n == 3);
    REPLY(200, "[" BOT("4000000002", "Working on it") "," BOT("4000000003", "READY\\nAdded a snake game.") "]");
    CHECK(!working && build == 4000000003);
    STEP(), shot(dir, "code_ready");
    CHECK(asked.n == 4 && strstr(asked.url, "/contents/kernel.bin?ref=frame-build") && !ran);
    REPLY(200, "KERNEL");
    CHECK(ran == 6 && !build && us.ran_low == 4000000003u);
    now += 60000000, STEP(), STEP();
    CHECK(asked.n == 4); // nothing more to wait for

    // After the restart: the conversation is back, and the same build is not fetched again.
    opened = working = loaded = 0, seen = build = 0;
    __builtin_memset(&us, 0, sizeof us);
    hub_open(), STEP();
    CHECK(asked.n == 5 && us.issue == 42 && strstr(asked.url, "/comments"));
    REPLY(200, "[" BY("Spencer0", "4000000001", "more") "," BOT("4000000003", "READY\\nAdded.") "]");
    STEP(), STEP();
    CHECK(!working && !build && asked.n == 5);

    // A second request in the same conversation, that fails; then one that is stopped.
    hub_ask("Faster"), STEP();
    CHECK(!strcmp(asked.body, "{\"body\": \"Faster\"}") && strstr(asked.url, "/issues/42/comments"));
    REPLY(201, "{\"id\":4000000009}");
    now += 6000000, STEP();
    REPLY(200, "[" BOT("4000000003", "READY\\nAdded.") "," BOT("4000000010", "FAILED\\nIt does not build.") "]");
    CHECK(!working && !build && asked.n == 7);
    hub_ask("Again"), STEP(), REPLY(201, "{}"), hub_stop();
    CHECK(strstr(asked.url, "/actions/workflows/frame.yml/runs?"));
    REPLY(200, "{\"total_count\":1,\"workflow_runs\":[{\"id\":17000000001,\"name\":\"Frame\"}]}");
    CHECK(strstr(asked.url, "/actions/runs/17000000001/cancel") && !strcmp(asked.method, "POST"));
    REPLY(202, "{}");

    // What Claude is doing: one comment that grows. Only what is new shows, and the short one at the end does not.
    hub_ask("Draw"), STEP(), REPLY(201, "{}");
    now += 6000000, STEP(), told[0] = 0;
    REPLY(200, "[" BOT("4000000010", "FAILED\\nNo") "," BY("Spencer0", "4000000011", "Draw") "," BOT("4000000012", "NOW\\nGetting ready\\nReading os/core/app.c") "]");
    CHECK(working && strstr(told, "K Getting ready|K Reading os/core/app.c|") && !strstr(told, "NOW"));
    now += 6000000, STEP(), told[0] = 0;
    REPLY(200, "[" BOT("4000000012", "NOW\\nGetting ready\\nReading os/core/app.c\\nWriting os/core/draw.c\\nRunning the tests") "]");
    CHECK(strstr(told, "K Writing os/core/draw.c|K Running the tests|") && !strstr(told, "Getting") && !strstr(told, "app.c"));
    STEP(), shot(dir, "code_steps");
    now += 6000000, STEP(), told[0] = 0;
    REPLY(200, "[" BOT("4000000012", "NOW\\nRead 1 files, changed 1") "," BOT("4000000013", "DONE\\nIt draws.") "]");
    CHECK(!working && !strstr(told, "Read 1") && strstr(told, "T It draws.|"));
    char steps[400];
    int at = 0;
    for (int i = 0; i < 30; i++) at += sprintf(steps + at, "s%d\n", i);
    told[0] = 0, now_lines = 0, show_steps(steps);
    CHECK(!strstr(told, "s17|") && strstr(told, "K s18|") && strstr(told, "K s29|") && now_lines == 30);

    // Refused, and no connection: said once, and asked only once.
    int n = asked.n;
    hub_ask("Hello"), STEP(), REPLY(401, "{}"), STEP(), STEP();
    CHECK(asked.n == n + 1 && !working && !pending[0] && !hub_ready());
    hub_key("\"\""), CHECK(!hub_ready()), hub_key("github_pat_DEF");
    shot(dir, "code_refused");
    hub_ask("Hello"), STEP(), down = 1, STEP(), down = 0, STEP(), STEP();
    CHECK(asked.n == n + 2 && !working);

    // Damaged answers: nothing may be read past the end.
    static const char *const bits[] = {"[", "]", "{", "}", "\"", "\\", ":", ",", "\"id\":", "\"body\":\"", "\"user\":", "{\"login\":\"github-actions[bot]\"}", "99999999999", "READY", "NOW\\n", "\\u20", " "};
    for (int round = 0; round < 3000; round++) {
        int k = snprintf(answer, sizeof answer, "[{");
        for (int i = rand() % 200; i > 0; i--) k += snprintf(answer + k, 40, "%s", bits[rand() % 17]);
        told[0] = 0, on_talk(answer);
    }
    // Settings: a newer version is offered, fetched and started. The old key does not matter.
    n = asked.n, ran = 0, mine = 57, no_key = 0, us.issue = 0, working = 0, build = 0;
    now += 60000000, app_start(SETTINGS, now), STEP(), STEP();
    CHECK(asked.n == n + 1 && strstr(asked.url, "/contents/version.txt?ref=frame-build") && strstr(asked.auth, "DEF"));
    REPLY(401, "{}"), STEP();
    CHECK(asked.n == n + 2 && !strstr(asked.auth, "Bearer") && us.key[0]);
    REPLY(200, "57\nThe same"), STEP();
    CHECK(hub_state() == UP_CURRENT);
    TAP(1115, 66), STEP(), shot(dir, "settings_current");
    app_start(HOME, now), now += 60000000, app_start(SETTINGS, now), STEP(), STEP();
    CHECK(asked.n == n + 3);
    REPLY(200, "58\nThe full show is a regular screensaver, and the choice is remembered after that\n"), STEP();
    CHECK(hub_state() == UP_READY && newest == 58);
    shot(dir, "settings_update"), TAP(1115, 66), STEP(), shot(dir, "settings_update_apps"), TAP(615, 66), STEP(), shot(dir, "settings_update_saver");
    CHECK(asked.n == n + 3 && !ran);
    TAP(1109, 730), STEP();
    CHECK(asked.n == n + 4 && strstr(asked.url, "/contents/kernel.bin") && hub_state() == UP_COMING);
    shot(dir, "settings_update_coming");
    TAP(1109, 730), STEP(), CHECK(asked.n == n + 4);
    REPLY(200, "damaged"), STEP();
    CHECK(hub_state() == UP_FAILED);
    shot(dir, "settings_update_failed");
    TAP(1109, 730), STEP(), app_start(HOME, now), REPLY(200, "KERNEL");
    CHECK(ran == 7 && hub_state() == UP_READY); // gone home meanwhile: no restart
    app_start(SETTINGS, now), STEP(), TAP(1109, 730), STEP(), STEP(), REPLY(200, "KERNEL"), STEP();
    CHECK(ran == 6 && hub_state() == UP_STARTING);
    static const char *const odd[] = {"", "\n", "99999999999999999", "x", "58", "Not found\n\n\n"};
    for (int i = 0; i < 6; i++) strcpy(answer, odd[i]), on_update(now, CHECKING, 1, 1), CHECK((unsigned)newest < 1000000000);
    newest = up = want_update = no_key = 0, mine = 0, checked = check_at = now + 4000000000000;

    hub_new(), hub_key(""), build = 0, working = 0;
    CHECK(!hub_ready() && !us.issue);
    app_start(HOME, now);
}
