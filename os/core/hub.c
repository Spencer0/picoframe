#include "hub.h"
#include "app.h"
#include "http.h"
#include "json.h"
#include "plat.h"

#define DEFAULT_REPO "Spencer0/picoframe"
#ifndef HUB_BASE
#define HUB_BASE "https://api.github.com/repos/" // a test build can go to a stand-in on the PC
#endif
#ifndef VERSION
#define VERSION 0
#endif
enum { REPLY_EVERY = 5000000, TALK = 24000 };
enum { IDLE, ASKING, READING, STOPPING, STOPPED, FETCHING, CHECKING, UPDATING }; // what the request that is under way is for

static struct { char key[200], repo[100]; int issue; uint32_t ran_low, ran_high; } us; // ran: the last build we started, as the number of its comment
static int loaded, doing, request, working, again, opened, want_latest, failures;
static uint64_t next_at, since, seen; // seen: the newest comment shown
static uint64_t now_id;               // the comment that says what Claude is doing. It grows while we watch
static int now_lines;                 // of it shown
static uint64_t build;                // the comment that says a build is ready
static int mine = VERSION, newest, up, no_key, want_update; // up: UP_..., no_key: GitHub refused it, and what is public opens without
static uint64_t check_at, checked;
static char title[80];                // what is new in the newest
static char pending[420];             // what was asked and not sent yet
static char body[1400], address[260], said[TALK];

static int slen(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}
static char *add(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return *p = 0, p;
}
static int begins(const char *s, const char *with) {
    while (*with) if (*s++ != *with++) return 0;
    return 1;
}
static int same(const char *a, const char *b) { return begins(a, b) && !a[slen(b)]; }

static void say(char kind, const char *s) {
    static char b[600];
    int n = 0;
    b[n++] = kind, b[n++] = ' ';
    while (*s && n < 598) b[n++] = *s++;
    b[n] = 0;
    code_line(b);
}
static void status(const char *s) { say(working ? 'B' : 'I', s); }

static void keep(void) { plat_save("github", &us, sizeof us); }

static void load(void) {
    if (loaded) return;
    loaded = 1;
    if (!plat_load("github", &us, sizeof us) || us.key[sizeof us.key - 1] || us.repo[sizeof us.repo - 1]) __builtin_memset(&us, 0, sizeof us);
    if (!us.repo[0]) add(us.repo, DEFAULT_REPO);
}

int hub_ready(void) { return load(), us.key[0] != 0; }
int hub_busy(void) { return working || pending[0] || build || doing == FETCHING; }
const char *hub_repo_name(void) { return load(), us.repo; }

void hub_key(const char *key) {
    load();
    int n = 0;
    for (; *key && n < (int)sizeof us.key - 1; key++) if (*key > ' ' && *key < 127 && *key != '"' && *key != '\'') us.key[n++] = *key;
    while (n < (int)sizeof us.key) us.key[n++] = 0;
    keep();
}

void hub_repo(const char *name) {
    load();
    int n = 0;
    for (; *name && n < (int)sizeof us.repo - 1; name++) if (*name > ' ' && *name < 127) us.repo[n++] = *name;
    us.repo[n] = 0, us.issue = 0;
    keep();
}

static char *escape(char *p, const char *s) { // to go between quotes
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') *p++ = '\\';
        *p++ = *s >= ' ' ? *s : ' ';
    }
    return *p = 0, p;
}

// ---- talking to GitHub ---------------------------------------------------

static void send(int what, const char *method, const char *path, const char *raw) {
    static char bearer[220];
    add(add(bearer, "Bearer "), us.key);
    int open = !us.key[0] || (no_key && what >= CHECKING);
    Head heads[4] = {{"Authorization", bearer}, {"Accept", raw ? raw : "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}, {"Content-Type", "application/json"}};
    add(add(add(address, HUB_BASE), us.repo), path);
    doing = what;
    request = http_ask(method, address, heads + open, (body[0] ? 4 : 3) - open, body, slen(body));
}

static char *issue_path(char *p) {
    p = add(p, "/issues/");
    return put_num(p, (unsigned)us.issue, 1);
}

static void send_ask(void) {
    char path[60] = "/issues", head[61];
    char *p = add(escape(add(body, "{\"body\": \""), pending), "\"");
    if (us.issue) add(issue_path(path), "/comments");
    else {
        int n = 0;
        while (pending[n] && n < 60) head[n] = pending[n], n++;
        head[n] = 0;
        p = add(escape(add(p, ", \"title\": \"Frame: "), head), "\"");
    }
    add(p, "}");
    send(ASKING, "POST", path, 0);
}

static void read_talk(void) {
    char path[60];
    body[0] = 0;
    add(issue_path(path), "/comments?per_page=100");
    send(READING, "GET", path, 0);
}

static void fetch_build(void) {
    body[0] = 0;
    say('K', "Fetching the new system");
    send(FETCHING, "GET", "/contents/kernel.bin?ref=frame-build", "application/vnd.github.raw+json");
}

static void show(char kind, char *s) { // line by line, leaving out what only looks good on a web page
    while (*s) {
        char *end = s;
        while (*end && *end != '\n') end++;
        int more = *end != 0;
        *end = 0;
        if (*s && !begins(s, "```")) say(kind == 'T' && begins(s, "- ") ? 'K' : kind, s);
        s = end + more;
    }
}

static void show_steps(char *s) { // the lines that are new, and not too many at once
    int n = 0, first;
    for (const char *p = s; *p; p++) n += *p == '\n' || !p[1];
    first = n - 12 > now_lines ? n - 12 : now_lines;
    for (int i = 0; i < first && *s; s++) i += *s == '\n';
    if (n > first) show('K', s);
    if (n > now_lines) now_lines = n; // the short version that stays behind is no news
}

static void on_talk(const char *s) { // a list of comments, the oldest first
    char who[60], owner[100];
    int n = 0;
    while (us.repo[n] && us.repo[n] != '/') owner[n] = us.repo[n], n++;
    owner[n] = 0;
    s = json_blank(s);
    if (*s++ != '[') return;
    while (*(s = json_blank(s)) == '{') {
        uint64_t id = json_number(json_member(s, "id"));
        const char *user = json_member(s, "user");
        json_text(user ? json_member(user, "login") : 0, who, sizeof who);
        int bot = same(who, "github-actions[bot]");
        if (bot && id && id >= seen) json_text(json_member(s, "body"), said, TALK);
        if (bot && id && id >= seen && begins(said, "NOW\n")) {
            if (id != now_id) now_id = id, now_lines = 0;
            seen = id;
            show_steps(said + 4);
        } else if (id > seen && (bot || same(who, owner))) { // anyone may write there; only these two count
            json_text(json_member(s, "body"), said, TALK);
            seen = id;
            if (!bot) {
                if (again) show('U', said), working = 1, since = 0;
            } else if (begins(said, "READY")) {
                working = 0;
                show('T', said + 5 + (said[5] == '\n' || said[5] == ' '));
                if (id > ((uint64_t)us.ran_high << 32 | us.ran_low)) build = id;
            } else if (begins(said, "DONE")) working = 0, show('T', said + 4 + (said[4] == '\n' || said[4] == ' '));
            else if (begins(said, "FAILED")) working = 0, show('E', said + 6 + (said[6] == '\n' || said[6] == ' '));
            else show('T', said);
        }
        s = json_blank(json_after(s));
        if (*s == ',') s++;
    }
}

static void trouble(void) {
    static char b[160];
    if (http_status == 401) add(b, "GitHub does not accept the key. Tap Connect for another."), hub_key("");
    else if (http_status == 403 || http_status == 404) add(add(add(b, "The key does not open "), us.repo), ", or something is missing there.");
    else if (http_status) *put_num(add(b, "GitHub answers "), (unsigned)http_status, 1) = 0;
    else add(add(b, "GitHub: "), http_why);
    say('E', b);
}

// ---- a newer version, for Settings ---------------------------------------

int hub_version(void) { return mine; }
int hub_newest(const char **what) { return *what = title, newest; }
int hub_state(void) { return up; }
void hub_check(uint64_t now) { if (!checked || now - checked > 30000000) check_at = 0; }
void hub_update(void) { if (up == UP_READY || up == UP_FAILED) up = UP_COMING, want_update = 1; }

static void fetch_raw(int what, const char *path) {
    web_lost();
    body[0] = 0;
    send(what, "GET", path, "application/vnd.github.raw+json");
}

static int in_settings;

static void on_update(uint64_t now, int was, int good, int came) {
    if (!good && came && http_status == 401 && us.key[0] && !no_key) { // an old key: a public repository opens without
        no_key = 1;
        if (was == CHECKING) check_at = 0;
        else want_update = 1;
        return;
    }
    if (was == CHECKING) {
        check_at = now + (good ? 300000000 : 15000000);
        if (!good) return;
        checked = now;
        const char *s = http_body;
        int n = 0, v = 0;
        while (*s >= '0' && *s <= '9' && v < 100000000) v = v * 10 + *s++ - '0';
        while (*s && *s != '\n') s++;
        if (*s) s++;
        for (; *s && *s != '\n' && n < (int)sizeof title - 1; s++) title[n++] = *s >= ' ' && *s < 127 ? *s : '?';
        title[n] = 0, newest = v;
        up = v > mine ? UP_READY : UP_CURRENT;
        return;
    }
    if (!in_settings) { up = UP_READY; return; } // gone to something else: no restart under their hands
    const char *why = !good ? came ? "GitHub does not hand it over." : http_why : plat_run(http_body, http_size);
    up = why ? UP_FAILED : UP_STARTING;
    int n = 0;
    if (why) for (; why[n] && n < (int)sizeof title - 1; n++) title[n] = why[n];
    if (why) title[n] = 0;
}

static void answered(uint64_t now) {
    int s = http_state(request), was = doing;
    if (s == HTTP_BUSY) return;
    int good = s == HTTP_DONE && http_status / 100 == 2;
    doing = IDLE;
    if (was >= CHECKING) return on_update(now, was, good, s == HTTP_DONE);
    if (!good && s == HTTP_FAILED && same(http_why, "something else was fetched") && was != ASKING) return; // the browser went first; try again later
    if (!good && was == READING && ++failures < 5) { // a hiccup
        next_at = now + (uint64_t)failures * REPLY_EVERY;
        return;
    }
    if (!good) {
        trouble();
        if (was == READING) working = 0, failures = 0;
        if (was == ASKING) working = 0, pending[0] = 0; // asking twice could do it twice
        status("");
        return;
    }
    failures = 0;
    if (was == ASKING) {
        if (!us.issue) us.issue = (int)json_number(json_member(http_body, "number")), seen = 0, keep();
        pending[0] = 0;
        next_at = now + REPLY_EVERY;
        status("Claude is on it");
    } else if (was == READING) {
        on_talk(http_body);
        again = 0, next_at = now + REPLY_EVERY;
        if (!working) status("");
    } else if (was == STOPPING) {
        const char *runs = json_member(http_body, "workflow_runs");
        runs = runs && *runs == '[' ? json_blank(runs + 1) : 0;
        uint64_t id = runs && *runs == '{' ? json_number(json_member(runs, "id")) : 0;
        if (!id) return;
        char path[60], digits[24];
        int n = 23;
        for (digits[n] = 0; id; id /= 10) digits[--n] = (char)('0' + id % 10);
        body[0] = 0;
        add(add(add(path, "/actions/runs/"), digits + n), "/cancel");
        send(STOPPED, "POST", path, 0);
    } else if (was == FETCHING) {
        if (build) us.ran_low = (uint32_t)build, us.ran_high = (uint32_t)(build >> 32), build = 0, keep();
        const char *why = plat_run(http_body, http_size);
        say(why ? 'E' : 'K', why ? why : "Starting it");
    }
}

// ---- for the Code app ----------------------------------------------------

void hub_open(void) {
    if (!hub_ready() || opened) return;
    opened = 1, seen = now_id = 0;
    if (us.issue) again = 1, next_at = 0, working = 1, status("Reading the conversation");
}

void hub_ask(const char *text) {
    int n = 0;
    for (; text[n] && n < (int)sizeof pending - 1; n++) pending[n] = text[n];
    pending[n] = 0;
    working = 1, since = 0;
    status("Sending");
}

void hub_new(void) {
    load();
    us.issue = 0, seen = now_id = 0, working = 0, again = 0, build = 0;
    keep();
}

void hub_stop(void) {
    working = 0, pending[0] = 0;
    say('E', "Stopped.");
    status("");
    body[0] = 0;
    send(STOPPING, "GET", "/actions/workflows/frame.yml/runs?status=in_progress&per_page=1", 0);
}

void hub_latest(void) { want_latest = 1; }

void hub_poll(uint64_t now, int watched, int settings) {
    static uint64_t told;
    static char b[60];
    in_settings = settings;
    if (!loaded && !settings) return;
    load();
    if (doing) return answered(now);
    if (settings && http_idle()) {
        if (want_update) return want_update = 0, fetch_raw(UPDATING, "/contents/kernel.bin?ref=frame-build");
        if (now >= check_at && up != UP_COMING && up != UP_STARTING) return fetch_raw(CHECKING, "/contents/version.txt?ref=frame-build");
    } else if (want_update && !settings) want_update = 0, up = UP_READY;
    if (!us.key[0]) return;
    if (pending[0]) return send_ask();
    if (want_latest || (build && watched)) { // never while someone is reading or playing something else
        want_latest = 0;
        return fetch_build();
    }
    if (!working || !us.issue) return;
    if (!since) since = told = now;
    if (watched && now - told > 1000000 && !again) {
        told = now;
        unsigned s = (unsigned)((now - since) / 1000000);
        char *p = put_num(add(b, "Claude is on it, "), s / 60, 1);
        *p++ = ':', put_num(p, s % 60, 2);
        status(b);
    }
    if (now >= next_at && (watched || http_idle())) read_talk();
}
