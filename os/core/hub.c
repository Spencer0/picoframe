#include "hub.h"
#include "app.h"
#include "http.h"
#include "plat.h"

#define DEFAULT_REPO "Spencer0/picoframe"
#ifndef HUB_BASE
#define HUB_BASE "https://api.github.com/repos/" // a test build can go to a stand-in on the PC
#endif
enum { REPLY_EVERY = 5000000, TALK = 24000 };
enum { IDLE, ASKING, READING, STOPPING, STOPPED, FETCHING }; // what the request that is under way is for

static struct { char key[200], repo[100]; int issue; uint32_t ran_low, ran_high; } us; // ran: the last build we started, as the number of its comment
static int loaded, doing, request, working, again, opened, want_latest, failures;
static uint64_t next_at, since, seen; // seen: the newest comment shown
static uint64_t build;                // the comment that says a build is ready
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

// ---- JSON ----------------------------------------------------------------

static const char *blank(const char *s) {
    while (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') s++;
    return s;
}

static const char *after_string(const char *s) { // s is at its first quote
    for (s++; *s && *s != '"'; s++) if (*s == '\\' && s[1]) s++;
    return *s ? s + 1 : s;
}

static const char *after_value(const char *s) {
    int depth = 0;
    s = blank(s);
    do {
        if (*s == '"') { s = after_string(s); continue; }
        if (*s == '{' || *s == '[') depth++;
        if (*s == '}' || *s == ']') { if (!depth) return s; depth--; }
        if (*s == ',' && !depth) return s;
        if (*s) s++;
    } while (*s && (depth || (*s != ',' && *s != '}' && *s != ']')));
    return s;
}

static const char *member(const char *s, const char *name) { // of the object at s; 0 if it has none
    s = blank(s);
    if (*s++ != '{') return 0;
    while (*(s = blank(s)) == '"') {
        const char *key = s + 1;
        s = blank(after_string(s));
        if (*s++ != ':') return 0;
        s = blank(s);
        if (begins(key, name) && key[slen(name)] == '"') return s;
        s = blank(after_value(s));
        if (*s == ',') s++;
    }
    return 0;
}

static int read_text(const char *s, char *out, int size) { // the string at s, as plain letters
    int n = 0;
    if (s && *s == '"') for (s++; *s && *s != '"' && n < size - 1; s++) {
        char c = *s;
        if (c == '\\') {
            c = *++s;
            if (c == 'u') {
                uint32_t v = 0;
                for (int i = 0; i < 4 && s[1]; i++) {
                    char d = *++s;
                    v = v * 16 + (uint32_t)(d <= '9' ? d - '0' : (d | 32) - 'a' + 10);
                }
                c = v < 128 ? (char)v : v == 0x2019 || v == 0x2018 ? '\'' : v == 0x201c || v == 0x201d ? '"' : v == 0x2013 || v == 0x2014 ? '-' : '?';
            } else c = c == 'n' ? '\n' : c == 't' ? ' ' : c == 'r' ? 0 : c;
            if (!*s) break;
        }
        if ((c >= ' ' && c < 127) || c == '\n') out[n++] = c;
        else if ((unsigned char)c >= 0xc0) out[n++] = (unsigned char)c == 0xe2 ? '-' : '?'; // the rest of the letter follows, and is dropped
    }
    out[n] = 0;
    return n;
}

static uint64_t read_number(const char *s) {
    uint64_t v = 0;
    while (s && *s >= '0' && *s <= '9') v = v * 10 + (uint64_t)(*s++ - '0');
    return v;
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
    Head heads[4] = {{"Authorization", bearer}, {"Accept", raw ? raw : "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}, {"Content-Type", "application/json"}};
    add(add(add(address, HUB_BASE), us.repo), path);
    doing = what;
    request = http_ask(method, address, heads, body[0] ? 4 : 3, body, slen(body));
}

static char *issue_path(char *p) {
    p = add(p, "/issues/");
    return put_num(p, (unsigned)us.issue, 1);
}

static void send_ask(void) {
    char path[60] = "/issues", title[61];
    char *p = add(escape(add(body, "{\"body\": \""), pending), "\"");
    if (us.issue) add(issue_path(path), "/comments");
    else {
        int n = 0;
        while (pending[n] && n < 60) title[n] = pending[n], n++;
        title[n] = 0;
        p = add(escape(add(p, ", \"title\": \"Frame: "), title), "\"");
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

static void on_talk(const char *s) { // a list of comments, the oldest first
    char who[60], owner[100];
    int n = 0;
    while (us.repo[n] && us.repo[n] != '/') owner[n] = us.repo[n], n++;
    owner[n] = 0;
    s = blank(s);
    if (*s++ != '[') return;
    while (*(s = blank(s)) == '{') {
        uint64_t id = read_number(member(s, "id"));
        const char *user = member(s, "user");
        read_text(user ? member(user, "login") : 0, who, sizeof who);
        int bot = same(who, "github-actions[bot]");
        if (id > seen && (bot || same(who, owner))) { // anyone may write there; only these two count
            read_text(member(s, "body"), said, TALK);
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
        s = blank(after_value(s));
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

static void answered(uint64_t now) {
    int s = http_state(request), was = doing;
    if (s == HTTP_BUSY) return;
    int good = s == HTTP_DONE && http_status / 100 == 2;
    doing = IDLE;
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
        if (!us.issue) us.issue = (int)read_number(member(http_body, "number")), seen = 0, keep();
        pending[0] = 0;
        next_at = now + REPLY_EVERY;
        status("Claude is on it");
    } else if (was == READING) {
        on_talk(http_body);
        again = 0, next_at = now + REPLY_EVERY;
        if (!working) status("");
    } else if (was == STOPPING) {
        const char *runs = member(http_body, "workflow_runs");
        runs = runs && *runs == '[' ? blank(runs + 1) : 0;
        uint64_t id = runs && *runs == '{' ? read_number(member(runs, "id")) : 0;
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
    opened = 1, seen = 0;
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
    us.issue = 0, seen = 0, working = 0, again = 0, build = 0;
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

void hub_poll(uint64_t now, int watched) {
    static uint64_t told;
    static char b[60];
    if (!loaded || !us.key[0]) return;
    if (doing) return answered(now);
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
