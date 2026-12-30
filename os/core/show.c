// The show: a news program of about five minutes, made from what news.c and weather.c collect. A list of shots is
// written when it starts, so the order stays and the stories, the people and the cameras change. A shot is painted
// whole when it begins. After that only the parts that move are, all of them in the same refresh of the screen.
#include "app.h"
#include "gfx.h"
#include "http.h"
#include "json.h"
#include "news.h"
#include "plat.h"
#include "world.h"

void date_text(const Clock *c, char *out);
#define S(x) ((uint64_t)((x) * 1000000.0))
enum { RED = 0xd23b46, NAVY = 0x0a1330, AMBER = 0xffc857 };
enum { TICK_Y = 716, LOGO_X = 1000, LOGO_Y = 652, LOW_Y = 602, STRAP_Y = 560, VIEW_H = STRAP_Y - 6, LETTERS = 15 };
enum { TITLE, HELLO, TEASE, TOP, OUTSIDE, FORECAST, QUICK, ROADS, WORLD, FINALLY, GOODBYE, KINDS };
enum { LEFT_SIDE, RIGHT_SIDE, CLOSE_UP, CAMERAS };

typedef struct { int kind, story, cam, who, len, n; } Shot; // who: 0 the anchor, 1 the other one. len in ms. n: the how manieth of its kind
static Shot shots[40];
static int shot_count, cur, run;                 // run: how many shows there were
static uint64_t shot_at;
static int cast_of[3], after;                    // the anchor, the other one, the reporter; -1 at night. after: whose shift is next
static int hour;
static int seen_px, wipe_x;                      // wipe_x: how far the next picture has come in, W + BAR when it is all there
enum { BAR = 70, WIPE = 420000 };

typedef struct { const char *text; int font, x, y, w, lh, until, from; } Words; // from: when it starts, ms into the shot
static Words words[3];
static int nwords;
static char said[3][SAY + 80];
static struct { float x, y, s; int who, speaks, mouth, blink, hy; uint64_t blink_at; } heads[2];
static int nheads;

static char *add(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return *p = 0, p;
}
static int len_of(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}
static int inside(int x, int y, int w, int h) { return x < gfx_right && x + w > gfx_left && y < gfx_bottom && y + h > gfx_top; }

// ---- choosing the stories ------------------------------------------------

static char low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static int is_letter(char c) { return low(c) >= 'a' && low(c) <= 'z'; }

static int has(const char *s, const char *what) { // as the start of a word, in any case. A trailing . means the whole word
#ifdef HAS_COUNT
    HAS_COUNT++;
#endif
    for (int i = 0; s[i]; i++) {
        if (low(s[i]) != what[0] || (i && is_letter(s[i - 1]))) continue;
        int k = 0;
        while (what[k] && what[k] != '.' && low(s[i + k]) == what[k]) k++;
        if (!what[k] || (what[k] == '.' && !is_letter(s[i + k]))) return 1;
    }
    return 0;
}
static int any(const char *s, const char *const *list) {
    int n = 0;
    for (; *list; list++) n += has(s, *list);
    return n;
}

enum { NEWS_, POLITICS, CONFLICT, MONEY, TECH, HEALTH, SPACE, SKY, SPORT, ARTS, LAW, NATURE, TOPICS };
static const char *const about[TOPICS][24] = {
    {0}, {"president", "senat", "congress", "trump", "election", "vote", "minister", "governor", "white house", "lawmaker", "parliament", "republican", "democrat", "mayor", "tariff", "policy", 0},
    {"war.", "strike", "attack", "missile", "military", "troops", "ceasefire", "drone", "army", "bomb", "soldier", "weapon", 0},
    {"market", "stock", "bank", "econom", "price", "inflation", "dollar", "billion", "tax", "trade", "jobs.", "wage", "company", "sales", 0},
    {"ai.", "software", "app.", "google", "apple", "chip", "computer", "robot", "code", "data", "linux", "phone", "internet", "hacker", "programming", "gpu", "openai", "anthropic", "show hn", "ask hn", 0},
    {"health", "doctor", "hospital", "vaccine", "disease", "cancer", "drug", "virus", "flu.", "medic", "patient", 0},
    {"space", "nasa", "moon", "mars.", "rocket", "planet", "telescope", "asteroid", "satellite", "galaxy", 0},
    {"storm", "snow", "rain", "flood", "hurricane", "tornado", "weather", "blizzard", "heat.", "cold.", "wildfire", "atmospheric", "earthquake", 0},
    {"game", "team", "nfl", "nba", "win.", "wins.", "coach", "season", "football", "soccer", "olympic", "cup.", "player", "match", "cricket", "tennis", 0},
    {"film", "movie", "music", "book", "art.", "artist", "actor", "singer", "show.", "museum", "tv.", "star.", "festival", "album", "novel", 0},
    {"court", "judge", "police", "trial", "law.", "lawsuit", "sue", "arrest", "charged", "prison", "guilty", "murder", 0},
    {"animal", "climate", "ocean", "bird", "dog", "cat.", "cats.", "species", "forest", "tree", "whale", "nature", "garden", "food", "recipe", 0}};
static const char *const grim[] = {"kill", "dead", "die.", "dies", "died", "death", "attack", "war.", "strike", "shoot", "shot", "crash", "murder", "missile", "abuse", "victim", "bomb", "storm", "flood", "arrest", "police", "court", "prison",
    "threat", "crisis", "fear", "cancer", "trump", "military", "sue", "fire.", "drone", "disease", "warn", "troops", "injur", "assault", "charged", "tariff", 0};
static const char *const light[] = {"ways", "life", "dog", "cat.", "cats", "music", "film", "movie", "recipe", "happy", "love", "museum", "baby", "festival", "book", "bird", "space", "fun.", "funny", "joy", "world record", "oldest", "tiny", "giant",
    "game", "art.", "garden", "cook", "puzzle", "best.", "dance", "new year", "holiday", "friend", "whale", "penguin", "photos", "built", "toy", 0};

static int find_topic(const Story *t) {
    int best = NEWS_, most = 0;
    for (int i = 1; i < TOPICS; i++) {
        int n = any(t->text, about[i]) * 2 + any(t->more, about[i]);
        if (n > most) most = n, best = i;
    }
    return best;
}

static const struct { const char *names[4], *label; short lat, lon; } places[] = { // roughly
    {{"cuba", "havana", 0}, "Havana, Cuba", 23, -82}, {{"ukrain", "kyiv", 0}, "Kyiv, Ukraine", 50, 30}, {{"russia", "moscow", "putin", 0}, "Moscow, Russia", 56, 38}, {{"israel", "jerusalem", "tel aviv", 0}, "Israel", 32, 35},
    {{"gaza", "palestin", 0}, "Gaza", 31, 34}, {{"iran", "tehran", 0}, "Tehran, Iran", 36, 51}, {{"iraq", "baghdad", 0}, "Baghdad, Iraq", 33, 44}, {{"syria", "damascus", 0}, "Damascus, Syria", 33, 36}, {{"leban", "beirut", 0}, "Beirut, Lebanon", 34, 35},
    {{"yemen", "houthi", 0}, "Yemen", 15, 44}, {{"saudi", "riyadh", 0}, "Saudi Arabia", 25, 47}, {{"qatar", "doha", 0}, "Doha, Qatar", 25, 51}, {{"dubai", "emirat", "uae.", 0}, "Dubai", 25, 55}, {{"turkey.", "turkish", "istanbul", 0}, "Turkey", 40, 32},
    {{"egypt", "cairo", 0}, "Cairo, Egypt", 30, 31}, {{"libya", 0}, "Libya", 32, 13}, {{"sudan", "khartoum", 0}, "Sudan", 15, 32}, {{"ethiopia", 0}, "Ethiopia", 9, 39}, {{"somali", 0}, "Somalia", 2, 45}, {{"kenya", "nairobi", 0}, "Nairobi, Kenya", -1, 37},
    {{"nigeria.", "nigerian", "lagos", 0}, "Nigeria", 9, 7}, {{"congo", 0}, "DR Congo", -4, 15}, {{"south africa", "johannesburg", "cape town", 0}, "South Africa", -26, 28}, {{"morocc", 0}, "Morocco", 34, -6}, {{"ghana", 0}, "Ghana", 6, 0}, {{"mali.", 0}, "Mali", 13, -8},
    {{"china", "chinese", "beijing", 0}, "Beijing, China", 40, 116}, {{"hong kong", 0}, "Hong Kong", 22, 114}, {{"taiwan", "taipei", 0}, "Taiwan", 25, 121}, {{"japan", "tokyo", 0}, "Tokyo, Japan", 36, 139}, {{"north korea", "pyongyang", 0}, "North Korea", 39, 126},
    {{"korea", "seoul", 0}, "South Korea", 37, 127}, {{"pakistan", "islamabad", 0}, "Pakistan", 33, 73}, {{"india.", "indian.", "delhi", "mumbai"}, "India", 28, 77}, {{"bangladesh", 0}, "Bangladesh", 24, 90}, {{"nepal", "everest", 0}, "Nepal", 28, 85}, {{"sri lanka", 0}, "Sri Lanka", 7, 80},
    {{"afghan", "kabul", "taliban", 0}, "Kabul, Afghanistan", 34, 69}, {{"myanmar", 0}, "Myanmar", 20, 96}, {{"thai", "bangkok", 0}, "Thailand", 14, 100}, {{"vietnam", "hanoi", 0}, "Vietnam", 21, 106}, {{"philippine", "manila", 0}, "Philippines", 14, 121}, {{"indonesia", "jakarta", "bali.", 0}, "Indonesia", -6, 107},
    {{"malaysia", 0}, "Malaysia", 3, 102}, {{"singapore", 0}, "Singapore", 1, 104}, {{"australia", "sydney", "melbourne", 0}, "Australia", -34, 151}, {{"new zealand", 0}, "New Zealand", -41, 175}, {{"uk.", "britain", "british", "london"}, "United Kingdom", 52, 0},
    {{"england", "starmer", "king charles", 0}, "United Kingdom", 52, 0}, {{"scotland", "scottish", 0}, "Scotland", 56, -4}, {{"ireland", "irish", "dublin", 0}, "Ireland", 53, -6}, {{"france", "french", "paris.", "macron"}, "Paris, France", 49, 2}, {{"german", "berlin", 0}, "Berlin, Germany", 52, 13},
    {{"spain", "spanish", "madrid", "barcelona"}, "Spain", 40, -4}, {{"portug", "lisbon", 0}, "Portugal", 39, -9}, {{"ital", "rome.", "milan", 0}, "Italy", 42, 12}, {{"vatican", "pope", 0}, "Vatican City", 42, 12}, {{"greece", "greek", "athens", 0}, "Greece", 38, 24}, {{"poland", "polish.", "warsaw", 0}, "Poland", 52, 21},
    {{"swed", "stockholm", 0}, "Sweden", 59, 18}, {{"norw", "oslo", 0}, "Norway", 60, 11}, {{"denmark", "danish", 0}, "Denmark", 56, 12}, {{"greenland", 0}, "Greenland", 64, -51}, {{"finland", "finnish", "helsinki", 0}, "Finland", 60, 25}, {{"iceland", 0}, "Iceland", 64, -21},
    {{"dutch", "netherlands", "amsterdam", 0}, "Netherlands", 52, 5}, {{"belgi", "brussels", "eu.", "nato"}, "Brussels", 51, 4}, {{"swiss", "switzerland", "geneva", 0}, "Switzerland", 47, 7}, {{"austria.", "vienna", 0}, "Austria", 48, 16}, {{"hungar", "budapest", 0}, "Hungary", 47, 19},
    {{"romania", 0}, "Romania", 44, 26}, {{"serbia", 0}, "Serbia", 45, 20}, {{"canad", "toronto", "ottawa", "montreal"}, "Canada", 45, -76}, {{"mexic", 0}, "Mexico City", 19, -99}, {{"haiti", 0}, "Haiti", 19, -72}, {{"venezuela", "caracas", "maduro", 0}, "Venezuela", 10, -67},
    {{"colombia.", "colombian", "bogota", 0}, "Colombia", 5, -74}, {{"brazil", "sao paulo", "rio de", 0}, "Brazil", -16, -48}, {{"argentin", "buenos aires", "milei", 0}, "Argentina", -35, -58}, {{"chile", 0}, "Chile", -33, -71}, {{"peru", 0}, "Peru", -12, -77}, {{"antarctic", 0}, "Antarctica", -54, -60}};
enum { PLACES = sizeof places / sizeof *places };

static int find_place(const Story *t) { // -1 if it does not say
    int in_more = -1;
    for (int i = 0; i < PLACES; i++) for (int k = 0; k < 4 && places[i].names[k]; k++) {
        if (has(t->text, places[i].names[k])) return i;
        if (in_more < 0 && has(t->more, places[i].names[k])) in_more = i;
    }
    return in_more;
}

// Looking for all those words takes the frame a millisecond a story, so what was found is remembered.
typedef struct { uint32_t of; int topic, place; } Fact;
static const Fact *facts(const Story *t) {
    static Fact known[256];
    uint32_t h = 2166136261u;
    for (const char *s = t->text; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    for (const char *s = t->more; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    if (!h) h = 1;
    Fact *f = &known[(h ^ h >> 16) % 256];
    if (f->of != h) *f = (Fact){h, find_topic(t), find_place(t)};
    return f;
}
static int topic(const Story *t) { return facts(t)->topic; }
static int place_of(const Story *t) { return facts(t)->place; }

static uint32_t told[64]; // the stories of the last shows, so that they do not come back at once
static int told_at;

static uint32_t mark(const Story *t) {
    uint32_t h = 2166136261u;
    for (const char *s = t->text; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h ? h : 1;
}
static int was_told(const Story *t) {
    uint32_t h = mark(t);
    for (int i = 0; i < 64; i++) if (told[i] == h) return 1;
    return 0;
}

static int alike(const char *a, const char *b) { // two long words in common: the same story in another paper
    static const char *const dull[] = {"after.", "says.", "with.", "over.", "from.", "that.", "this.", "have.", "will.", "about.", "what.", "their.", "they.", "into.", "news.", "more.", "live.", "year.", "than.", 0};
    int n = 0;
    for (int i = 0; a[i];) {
        char w[24];
        int k = 0;
        while (a[i] && !is_letter(a[i])) i++;
        for (; is_letter(a[i]); i++) if (k < 22) w[k++] = low(a[i]);
        w[k] = 0;
        if (k >= 4 && has(b, w) && !any(w, dull)) n++;
    }
    return n >= 2;
}

static int picked[20], npicked;
static uint8_t gone[256]; // the stories that are in this show, or are the same as one that is

static int take(int want) { // the best story not yet in this show. want: TOP, QUICK, WORLD or FINALLY. -1 if there is none
    int n, best = -1, most = -1000;
    const Story *t = news_stories(&n);
    if (n > (int)sizeof gone) n = sizeof gone;
    if (!npicked) __builtin_memset(gone, 0, sizeof gone);
    for (int i = 0; i < n; i++) {
        if (gone[i]) continue;
        int score = -i / 2 - (was_told(&t[i]) ? 60 : 0), place = place_of(&t[i]), about_ = topic(&t[i]);
        if (want == TOP || want == FINALLY) score += t[i].more[0] ? 30 : -70;
        for (int k = 0; k < npicked; k++) score -= (place >= 0 && place == place_of(&t[picked[k]]) ? 25 : 0) + (about_ == topic(&t[picked[k]]) ? 4 : 0);
        if (want == TOP) score -= any(t[i].text, light) * 12;
        if (want == WORLD && place < 0) continue;
        if (want == FINALLY) score += (any(t[i].text, light) * 2 + any(t[i].more, light)) * 15 - (any(t[i].text, grim) * 2 + any(t[i].more, grim)) * 25;
        if (want == FINALLY && any(t[i].text, grim)) continue;
        if (score > most) most = score, best = i;
    }
    if (best < 0 || npicked == 20) return -1;
    picked[npicked++] = best;
    for (int i = 0; i < n; i++) if (i == best || (!gone[i] && alike(t[i].text, t[best].text))) gone[i] = 1;
    return best;
}

// ---- writing the program -------------------------------------------------

static void shot(int kind, int story, int cam, int who, int len, int n) {
    if (shot_count < 40) shots[shot_count++] = (Shot){kind, story, cam, who, len, n};
}

static Story stories_[20]; // our own copies: new ones may come in the middle of the show

static void write_show(void) {
    int n, top[3], tops = 0, quick[5], quicks = 0, world[3], worlds = 0, last;
    const Story *t = news_stories(&n);
    npicked = shot_count = 0;
    while (tops < 3 && (top[tops] = take(TOP)) >= 0) tops++;
    last = take(FINALLY);
    while (worlds < 3 && (world[worlds] = take(WORLD)) >= 0) worlds++;
    while (quicks < 5 && (quick[quicks] = take(QUICK)) >= 0) quicks++;
    for (int i = 0; i < npicked; i++) stories_[i] = t[picked[i]], told[told_at++ % 64] = mark(&t[picked[i]]);
    int at = 0, a[3], b, c[3], d[5];
    for (int i = 0; i < tops; i++) a[i] = at++;
    b = last >= 0 ? at++ : -1;
    for (int i = 0; i < worlds; i++) c[i] = at++;
    for (int i = 0; i < quicks; i++) d[i] = at++;
    shot(TITLE, -1, 0, 0, 3600, 0);
    shot(HELLO, -1, 0, 0, 5200, 0);
    for (int i = 0; i < tops; i++) shot(TEASE, a[i], 0, 0, 4000, i);
    for (int i = 0; i < tops; i++) shot(TOP, a[i], (run + i) % CAMERAS, (run + i) & 1, 18000, i);
    static char w[SAY];
    if (weather_say(w, sizeof w)) shot(OUTSIDE, -1, 0, 2, 13000, 0), shot(FORECAST, -1, 0, 2, 22000, 0);
    for (int i = 0; i < quicks; i++) {
        int len = 2600 + (len_of(t[quick[i]].text) + len_of(t[quick[i]].more)) * 1000 / LETTERS;
        shot(QUICK, d[i], 0, (run + i) & 1, len < 6500 ? 6500 : len > 17000 ? 17000 : len, i);
    }
    shot(ROADS, -1, 0, 1, 25000, 0);
    for (int i = 0; i < worlds; i++) shot(WORLD, c[i], 0, 0, 15000, i);
    if (b >= 0) shot(FINALLY, b, CLOSE_UP, run & 1, 20000, 0);
    shot(GOODBYE, -1, 0, 0, 12000, 0);
}

// ---- pieces of a picture -------------------------------------------------

// Words up to letter `upto`, in lines of at most w. Returns how many lines the whole of it takes.
static int wrap(int font, int x0, int y, int w, int lh, const char *s, uint32_t c, int upto, int *line_of) {
    int x = x0, line = 0, i = 0;
    while (s[i]) {
        char word[SAY];
        int n = 0, from = i;
        while (s[i] && s[i] != ' ' && n < SAY - 1) word[n++] = s[i++];
        word[n] = 0;
        while (s[i] == ' ') i++;
        int wide = gfx_text_w(font, word);
        if (x > x0 && x + wide > x0 + w) x = x0, line++;
        if (from <= upto) {
            if (inside(x, y + line * lh - 60, wide, 80)) gfx_text(font, x, y + line * lh, LEFT, word, c, 255);
            if (line_of) *line_of = line;
        }
        x += wide + gfx_text_w(font, " ");
    }
    return line + 1;
}

static int height(int font, int w, const char *s) { // in lines, without drawing
    int l = gfx_left, t = gfx_top, r = gfx_right, b = gfx_bottom;
    gfx_clip(0, 0, 0, 0);
    int n = wrap(font, 0, 0, w, 10, s, 0, -1, 0);
    return gfx_clip(l, t, r, b), n;
}

// As much of it as goes into so many lines: whole sentences if one does, else whole words.
static const char *fit(int font, int w, int lines, const char *s) {
    static char b[SAY + 80];
    if (height(font, w, s) <= lines) return s;
    int n = 0, end = 0, a = 0, z;
    while (s[n] && n < (int)sizeof b - 4) b[n] = s[n], n++;
    for (z = n; z - a > 1;) { // the most letters that fit
        int mid = (a + z) / 2;
        for (int i = 0; i < 3; i++) b[mid + i] = '.';
        b[mid + 3] = 0;
        if (height(font, w, b) <= lines) a = mid;
        else z = mid;
        for (int i = 0; i < 4; i++) b[mid + i] = mid + i < n ? s[mid + i] : 0;
    }
    for (int i = 1; i < a; i++) if (s[i] == '.' && s[i + 1] == ' ' && i > 30) end = i + 1;
    if (end) return b[end] = 0, b;
    while (a > 1 && s[a] != ' ') a--;
    for (int i = 0; i < 3; i++) b[a + i] = '.';
    return b[a + 3] = 0, b;
}

static void town(int base, uint32_t wall, int lit, int tall) { // a row of buildings standing on base
    static const short b[20][2] = {{70, 210}, {60, 270}, {74, 170}, {54, 250}, {80, 310}, {60, 200}, {70, 280}, {54, 180}, {58, 240}, {76, 160}, {52, 290}, {68, 220}, {84, 180}, {56, 330}, {62, 230}, {72, 190}, {58, 260}, {66, 300}, {74, 200}, {60, 250}};
    for (int i = 0, x = 0; x < W; x += b[i++ % 20][0]) {
        int w = b[i % 20][0] - 6, h = b[i % 20][1] * tall / 100;
        if (!inside(x, base - h, w, h)) continue;
        gfx_fill(x, base - h, w, h, wall, 255);
        for (int k = 0; k < h / 40; k++) gfx_fill(x + 10 + (i * 7 + k * 5) % 3 * 14, base - h + 14 + k * 38, 10, 14, 0xffd98a, lit);
    }
}

static int dark(void) { return hour < 7 || hour >= 17; }

static void outdoors(int base, int tall) { // the town at this time of day, in this weather
    Clock c;
    plat_clock(&c);
    uint32_t a, b;
    sky(c.hour * 60 + c.min, &a, &b);
    if (weather_code() >= 3) a = gfx_mix(a, dark() ? 0x1a2030 : 0x6c7c8c, 170), b = gfx_mix(b, dark() ? 0x2a3040 : 0xa4b0ba, 170);
    gfx_gradient(a, b);
    if (weather_code() < 3 && inside(1040, 60, 140, 140)) {
        if (dark()) gfx_crescent(1110, 130, 46, 0xf4ecc8, 255);
        else gfx_round(1060, 80, 100, 100, 50, 0xffe08a, 255);
    }
    town(base, gfx_mix(b, 0x101a34, dark() ? 225 : 150), dark() ? 200 : 50, tall + 25);
    town(base, gfx_mix(b, 0x0c1530, dark() ? 245 : 200), dark() ? 230 : 70, tall);
}

static void studio(void) { // blue panels, the town behind glass
    gfx_gradient(cast_of[0] < 0 ? 0x050a1c : 0x0b1a45, cast_of[0] < 0 ? 0x14305c : 0x2466b4);
    town(STRAP_Y + 40, cast_of[0] < 0 ? 0x0b1a38 : 0x13306a, 110, 100);
    for (int i = 0; i < 4; i++) gfx_line((float)(i * 430 - 120), 620, (float)(i * 430 + 160), -20, 5, 0x5fa8ff, 40);
}

static void icon(int what, float cx, float cy, float s) { // about 160 wide at 1
#define R(x, y, w, h, r, c) gfx_round((int)(cx + (x) * s), (int)(cy + (y) * s), (int)((w) * s + .5f), (int)((h) * s + .5f), (int)((r) * s), c, 255)
#define L(x0, y0, x1, y1, w, c) gfx_line(cx + (x0) * s, cy + (y0) * s, cx + (x1) * s, cy + (y1) * s, (w) * s, c, 255)
    enum { INK = 0xffffff, SOFT = 0xcfe0ff };
    switch (what) {
    case POLITICS: // a dome on columns
        R(-34, -58, 68, 80, 34, INK), R(-5, -82, 10, 30, 5, INK), R(-60, -14, 120, 14, 4, INK);
        for (int i = 0; i < 5; i++) R(-54 + i * 24, 4, 12, 46, 3, SOFT);
        R(-72, 54, 144, 16, 4, INK);
        break;
    case CONFLICT: // a triangle that warns
        L(0, -62, -70, 56, 16, 0xffc857), L(-70, 56, 70, 56, 16, 0xffc857), L(70, 56, 0, -62, 16, 0xffc857), L(0, -20, 0, 14, 14, INK), R(-8, 28, 16, 16, 8, INK);
        break;
    case MONEY:
        for (int i = 0; i < 4; i++) R(-70 + i * 37, 40 - i * 24, 27, 28 + i * 24, 5, SOFT);
        L(-66, 10, -20, -22, 9, 0x3ddc97), L(-20, -22, 14, -14, 9, 0x3ddc97), L(14, -14, 66, -66, 9, 0x3ddc97), L(66, -66, 40, -66, 9, 0x3ddc97), L(66, -66, 66, -40, 9, 0x3ddc97);
        break;
    case TECH:
        for (int i = 0; i < 4; i++) L(-39 + i * 26, -72, -39 + i * 26, 72, 8, SOFT), L(-72, -39 + i * 26, 72, -39 + i * 26, 8, SOFT);
        R(-54, -54, 108, 108, 16, INK), R(-34, -34, 68, 68, 10, 0x2b4a8c);
        break;
    case HEALTH: R(-66, -66, 132, 132, 30, INK), R(-15, -46, 30, 92, 6, RED), R(-46, -15, 92, 30, 6, RED); break;
    case SPACE: R(-46, -46, 92, 92, 46, AMBER), L(-78, 26, 78, -26, 9, INK), R(-66, -66, 10, 10, 5, INK), R(56, 44, 12, 12, 6, INK), R(40, -70, 8, 8, 4, INK); break;
    case SKY: weather_icon(cx, cy, 1.15f * s, 95, 1); break;
    case SPORT: // a cup
        L(-40, -44, -62, -30, 10, AMBER), L(-62, -30, -36, 2, 10, AMBER), L(40, -44, 62, -30, 10, AMBER), L(62, -30, 36, 2, 10, AMBER);
        R(-42, -62, 84, 84, 38, AMBER), R(-42, -62, 84, 36, 6, AMBER), R(-8, 16, 16, 30, 3, AMBER), R(-36, 44, 72, 18, 5, INK);
        break;
    case ARTS: // a clapper
        R(-66, -20, 132, 84, 10, INK), L(-60, -34, 60, -62, 18, INK);
        for (int i = 0; i < 4; i++) L(-44 + i * 32, -30 - i * 7, -34 + i * 32, -46 - i * 7, 8, 0x24305c);
        L(-14, 2, -14, 44, 8, RED), L(-14, 2, 24, 23, 8, RED), L(-14, 44, 24, 23, 8, RED);
        break;
    case LAW: // scales
        R(-5, -64, 10, 120, 4, INK), R(-40, 54, 80, 12, 5, INK), L(-62, -44, 62, -44, 9, INK);
        for (int k = -1; k < 2; k += 2) L(k * 58, -44, k * 58 - 24, 6, 4, SOFT), L(k * 58, -44, k * 58 + 24, 6, 4, SOFT), R(k * 58 - 30, 4, 60, 16, 8, AMBER);
        break;
    case NATURE: // a leaf
        R(-50, -50, 100, 100, 50, 0x3ddc97), R(0, -58, 58, 58, 6, 0x3ddc97), L(-62, 62, 34, -34, 8, INK), L(-10, 10, -10, -24, 6, INK), L(-10, 10, 24, 10, 6, INK);
        break;
    default: // a newspaper
        R(-62, -58, 124, 116, 10, INK), R(-48, -44, 96, 18, 3, RED), R(-48, -16, 42, 58, 3, 0x9fb4d8);
        for (int i = 0; i < 4; i++) R(4, -16 + i * 16, 44, 7, 3, 0x9fb4d8);
    }
#undef R
#undef L
}

static uint32_t shade(int what) { // a color for each topic
    static const uint32_t c[TOPICS] = {0x2a5298, 0x34499c, 0x8c2f39, 0x1f7a5c, 0x3a3f8f, 0x9c3d54, 0x2b2358, 0x3a5876, 0x2d7d46, 0x7a3b8f, 0x5a4a3a, 0x1f6b52};
    return c[what];
}

static int bar_font(const char *s) { return height(F_BOLD, 920, s) <= 2 ? F_BOLD : F_UI; } // the bar has room for two large lines or three small ones
static int bar_y(int font, const char *s) { return LOW_Y + 57 + gfx_cap(font) / 2 - (height(font, 920, s) - 1) * (font == F_BOLD ? 51 : 36) / 2; }

static void lower(const char *strap, const char *head) { // the bar with the headline
    if (!inside(0, STRAP_Y, W, TICK_Y - STRAP_Y)) return;
    int w = gfx_text_w(F_UI, strap) + 48;
    gfx_fill(0, STRAP_Y, w, LOW_Y - STRAP_Y, RED, 255);
    gfx_text(F_UI, 24, STRAP_Y + 33, LEFT, strap, 0xffffff, 255);
    gfx_fill(0, LOW_Y, W, TICK_Y - LOW_Y, 0xffffff, 255);
    gfx_fill(0, LOW_Y, 10, TICK_Y - LOW_Y, RED, 255);
    if (!head[0]) return;
    int font = bar_font(head), lh = font == F_BOLD ? 51 : 36;
    head = fit(font, 920, 3, head);
    wrap(font, 34, bar_y(font, head), 920, lh, head, 0x101a30, 1000, 0);
}

static void clock_chip(void) {
    Clock c;
    plat_clock(&c);
    char s[12], *p = put_num(s, (unsigned)((c.hour + 11) % 12 + 1), 1);
    *p++ = ':', p = put_num(p, (unsigned)c.min, 2), add(p, c.hour < 12 ? " AM" : " PM");
    gfx_fill(LOGO_X + 126, LOGO_Y - 40, W - LOGO_X - 126, 40, NAVY, 255);
    gfx_text(F_SMALL, (LOGO_X + 126 + W) / 2, LOGO_Y - 11, CENTER, s, 0xffffff, 255);
}

static void person(int k) {
    if (heads[k].who < 0) { news_chair(heads[k].x, heads[k].y); return; }
    news_anchor(heads[k].who, heads[k].x, heads[k].y, heads[k].s, heads[k].mouth, heads[k].blink, 0, (float)heads[k].hy);
}

// ---- the maps ------------------------------------------------------------

// The state's highways and water, asked for once. Kept in thousandths of a degree from where the frame is.
#define SHAPES "https://data.wsdot.wa.gov/arcgis/rest/services/Shared/"
#define COARSE "&outSR=4326&f=json&geometryPrecision=3&maxAllowableOffset=0.002"
static const char *const shapes[3] = {SHAPES "MajorShorelinesData/MapServer/0/query?where=1%3D1&outFields=OBJECTID" COARSE,
    SHAPES "MajorLakesData/MapServer/0/query?where=1%3D1&outFields=OBJECTID" COARSE,
    SHAPES "StateRoutes/MapServer/0/query?where=RelRouteType%3D%27%27&outFields=RT_TYPEA,StateRouteNumber" COARSE};
enum { POINTS = 16000, PATHS = 900, MAP_H = VIEW_H };
static struct { short x, y; } points[POINTS];
static struct { int first, count; short number; char kind; } paths[PATHS]; // kind: water, highway, interstate
enum { WATER, HIGHWAY, INTERSTATE };
static int npoints, npaths, map_step, map_request, map_painted;
static uint64_t map_next;
static uint32_t map_px[W * H];

static void read_shapes(const char *s, int water) {
    int lat0 = news_thousandths(weather_at(0)), lon0 = news_thousandths(weather_at(1));
    const char *f = json_member(s, "features");
    if (!f || *f != '[') return;
    for (f = json_blank(f + 1); *f == '{';) {
        const char *a = json_member(f, "attributes"), *g = json_member(f, "geometry"), *p = g ? json_member(g, water ? "rings" : "paths") : 0, *end = json_after(f), *v;
        char type[4] = "", number[6] = "";
        if (a && (v = json_member(a, "RT_TYPEA"))) json_text(v, type, sizeof type);
        if (a && (v = json_member(a, "StateRouteNumber"))) json_text(v, number, sizeof number);
        for (int depth = 0; p && p < end && *p; p++) { // [[[x,y],[x,y]],[[x,y]]]
            if (*p == ']' && --depth <= 0) break;
            if (*p != '[') continue;
            if (++depth == 2) {
                if (npaths == PATHS) return;
                paths[npaths].first = npoints, paths[npaths].count = 0, paths[npaths].number = (short)json_number(number);
                paths[npaths++].kind = water ? WATER : type[0] == 'I' ? INTERSTATE : HIGHWAY;
            }
            if (depth == 3) {
                int x = news_thousandths(p + 1) - lon0, y;
                const char *q = p + 1;
                while (q < end && *q && *q != ',' && *q != ']') q++;
                if (*q != ',' || npoints == POINTS || !npaths) return;
                y = news_thousandths(q + 1) - lat0;
                points[npoints].x = (short)(x > 32000 ? 32000 : x < -32000 ? -32000 : x), points[npoints++].y = (short)(y > 32000 ? 32000 : y < -32000 ? -32000 : y);
                paths[npaths - 1].count++;
            }
        }
        f = json_blank(end);
        if (*f != ',') break;
        f = json_blank(f + 1);
    }
}

static void fetch_map(uint64_t now) {
    int n;
    if (map_request) {
        int s = http_state(map_request);
        if (s == HTTP_BUSY) return;
        map_request = 0, map_next = now + S(2);
        if (s == HTTP_DONE && http_status == 200) read_shapes(http_body, map_step < 2), map_step++;
        else map_next = now + S(120);
        if (map_step == 3) plat_log("show: the map is here");
        return;
    }
    if (news_jams(&n), n < 0 || map_step == 3 || now < map_next || !news_quiet() || !http_idle()) return;
    if (cur < shot_count && (shots[cur].kind == ROADS || shots[cur].kind == WORLD)) return; // reading it takes a moment
    web_lost();
    map_request = http_get(shapes[map_step]);
}

enum { KM = 11, MID_Y = 285 }; // pixels for a km, and the row our place is on
static float map_x(int x) { return W / 2 + (float)x * .0749f * KM; }
static float map_y(int y) { return MID_Y - (float)y * .1112f * KM; }

static void paint_map(void) { // to map_px. Takes a while: once
    static short cross[W][48];
    static uint8_t crossed[W];
    uint32_t *screen = gfx_px;
    int l = gfx_left, t = gfx_top, r = gfx_right, b = gfx_bottom;
    gfx_px = map_px, gfx_clip(0, 0, W, H);
    gfx_fill(0, 0, W, H, 0x1c3b36, 255);
    __builtin_memset(crossed, 0, sizeof crossed);
    for (int i = 0; i < npaths; i++) for (int k = 1; paths[i].kind == WATER && k < paths[i].count; k++) {
        int j = paths[i].first + k;
        float x0 = map_x(points[j - 1].x), y0 = map_y(points[j - 1].y), x1 = map_x(points[j].x), y1 = map_y(points[j].y);
        if (x0 > x1) { float q = x0; x0 = x1, x1 = q, q = y0, y0 = y1, y1 = q; }
        if (x1 < 0 || x0 >= W || x1 - x0 < .0001f) continue;
        for (int x = x0 < 0 ? 0 : (int)(x0 + .5f); x < W && x + .5f < x1; x++) if (x + .5f >= x0 && crossed[x] < 48) {
            float y = y0 + (y1 - y0) * (x + .5f - x0) / (x1 - x0);
            cross[x][crossed[x]++] = (short)(y < -1 ? -1 : y > H ? H : y);
        }
    }
    for (int x = 0; x < W; x++) {
        for (int i = 1; i < crossed[x]; i++) for (int k = i; k && cross[x][k - 1] > cross[x][k]; k--) { short q = cross[x][k]; cross[x][k] = cross[x][k - 1], cross[x][k - 1] = q; }
        for (int i = 0; i + 1 < crossed[x]; i += 2) gfx_fill(x, cross[x][i], 1, cross[x][i + 1] - cross[x][i], 0x163a63, 255);
    }
    for (int pass = 0; pass < 4; pass++) for (int i = 0; i < npaths; i++) for (int k = 1; paths[i].kind == (pass < 2 ? HIGHWAY : INTERSTATE) && k < paths[i].count; k++) {
        int j = paths[i].first + k;
        float x0 = map_x(points[j - 1].x), y0 = map_y(points[j - 1].y), x1 = map_x(points[j].x), y1 = map_y(points[j].y);
        if ((x0 < 0 && x1 < 0) || (x0 > W && x1 > W) || (y0 < 0 && y1 < 0) || (y0 > MAP_H + 60 && y1 > MAP_H + 60)) continue;
        static const struct { int w; uint32_t c; } pen[4] = {{9, 0x12241f}, {5, 0x8fb8a4}, {17, 0x12241f}, {11, 0xf2b84a}};
        gfx_line(x0, y0, x1, y1, (float)pen[pass].w, pen[pass].c, 255);
    }
    int labels[24][3], n = 0;
    for (int i = 0; i < npaths; i++) for (int k = 0; paths[i].kind != WATER && k < paths[i].count; k++) { // each road's number, where it does not lie on another
        int x = (int)map_x(points[paths[i].first + k].x), y = (int)map_y(points[paths[i].first + k].y), clash = 0;
        if (x < 60 || x > W - 60 || y < 110 || y > MAP_H - 50 || (x > W / 2 - 60 && x < W / 2 + 60 && y > MID_Y - 45 && y < MID_Y + 45)) continue;
        for (int q = 0; q < n; q++) if (labels[q][2] == paths[i].number || ((labels[q][0] - x) * (labels[q][0] - x) + (labels[q][1] - y) * (labels[q][1] - y) < 90 * 90)) clash = 1;
        if (clash || n == 24) continue;
        labels[n][0] = x, labels[n][1] = y, labels[n++][2] = paths[i].number;
        char s[8];
        put_num(s, (unsigned)paths[i].number, 1);
        int w = gfx_text_w(F_SMALL, s) + 22, big = paths[i].kind == INTERSTATE;
        gfx_round(x - w / 2 - 2, y - 19, w + 4, 38, 10, 0xffffff, 255);
        gfx_round(x - w / 2, y - 17, w, 34, 8, big ? 0x2450a8 : 0x2f5a4c, 255);
        gfx_text(F_SMALL, x, y + 9, CENTER, s, 0xffffff, 255);
    }
    gfx_px = screen, gfx_clip(l, t, r, b);
    map_painted = map_step;
}

static void copy_from(const uint32_t *px, int b) { // what is in the clip, down to b
    if (gfx_bottom < b) b = gfx_bottom;
    for (int x = gfx_left; x < gfx_right && gfx_top < b; x++) __builtin_memcpy(gfx_px + (W - 1 - x) * H + gfx_top, px + (W - 1 - x) * H + gfx_top, (unsigned)(b - gfx_top) * 4);
}

static uint32_t back_px[W * H]; // what is behind the people. It stays the same for a whole shot

static void paint_back(int kind) {
    static int there; // which one is in back_px: the studio by day or by night
    int want = kind == OUTSIDE || kind == FINALLY ? 0 : cast_of[0] < 0 ? 1 : 2;
    if (want && want == there) return;
    there = want;
    uint32_t *screen = gfx_px;
    int l = gfx_left, t = gfx_top, r = gfx_right, b = gfx_bottom;
    gfx_px = back_px, gfx_clip(0, 0, W, H);
    if (kind == OUTSIDE) outdoors(STRAP_Y + 40, 85);
    else if (kind == FINALLY) gfx_gradient(0x4a2a5e, 0xd07048), town(STRAP_Y + 40, 0x5a3560, 160, 100);
    else studio();
    gfx_px = screen, gfx_clip(l, t, r, b);
}

static int pin, pin_r; // the incident that is told, and how big its ring is

static void pins(void) {
    int n;
    const Jam *j = news_jams(&n);
    int hx = W / 2, hy = MID_Y;
    if (inside(hx - 14, hy - 14, 28, 28)) gfx_round(hx - 13, hy - 13, 26, 26, 13, 0xffffff, 255), gfx_round(hx - 8, hy - 8, 16, 16, 8, 0x3d7bfe, 255); // here we are
    for (int k = 0; k < n; k++) {
        int i = (pin + 1 + k) % n, x = (int)map_x(j[i].lon - news_thousandths(weather_at(1))), y = (int)map_y(j[i].lat - news_thousandths(weather_at(0))); // the one told last, on top
        uint32_t c = j[i].rank < 1000 ? 0xff4a4a : 0xff9a2e;
        if (!inside(x - 46, y - 46, 92, 92)) continue;
        if (i == pin) gfx_round(x - pin_r, y - pin_r, 2 * pin_r, 2 * pin_r, pin_r, c, 110);
        gfx_round(x - 20, y - 20, 40, 40, 20, 0xffffff, 255), gfx_round(x - 16, y - 16, 32, 32, 16, c, 255);
        gfx_line((float)x, (float)y - 7, (float)x, (float)y + 1, 5, 0xffffff, 255), gfx_round(x - 3, y + 5, 6, 6, 3, 0xffffff, 255);
    }
}

static float eye_x, eye_y, eye_from_x, eye_from_y, eye_to_x, eye_to_y; // the middle of the world map, in dots
static int ring;

static void globe(void) { // the world in dots, seen from eye
    enum { DOT = 30, FAT = 22 };
    gfx_gradient(0x0a1c40, 0x123a70);
    float x0 = eye_x - 440.f / DOT, y0 = eye_y - 280.f / DOT; // the place comes to the left of the words
    for (int gx = (int)x0 - 1 + (gfx_left / DOT); gx <= (int)x0 + gfx_right / DOT + 2; gx++) {
        int wx = (gx % WORLD_W + WORLD_W) % WORLD_W, x = (int)((gx - x0) * DOT);
        for (int gy = (int)y0 - 1 + gfx_top / DOT; gy <= (int)y0 + gfx_bottom / DOT + 2; gy++) {
            int y = (int)((gy - y0) * DOT);
            if (gy < 0 || gy >= WORLD_H || y > LOW_Y || !(world_land[gy][wx / 8] >> wx % 8 & 1)) continue;
            gfx_fill(x + 5, y, FAT - 10, FAT, 0x4f9be8, 255), gfx_fill(x, y + 5, 5, FAT - 10, 0x4f9be8, 255), gfx_fill(x + FAT - 5, y + 5, 5, FAT - 10, 0x4f9be8, 255);
            gfx_fill(x + 2, y + 2, 3, 3, 0x4f9be8, 255), gfx_fill(x + FAT - 5, y + 2, 3, 3, 0x4f9be8, 255), gfx_fill(x + 2, y + FAT - 5, 3, 3, 0x4f9be8, 255), gfx_fill(x + FAT - 5, y + FAT - 5, 3, 3, 0x4f9be8, 255);
        }
    }
}

// ---- the shots -----------------------------------------------------------

static const Story *story(void) { return &stories_[shots[cur].story < 0 ? 0 : shots[cur].story]; }

static void say(const char *text, int font, int x, int y, int w, int lh, int from) { words[nwords++] = (Words){text, font, x, y, w, lh, -1, from}; }
static void seat(int who, float x, float y, float s, int speaks) { // speaks: which of the words, -1 for none
    heads[nheads].who = cast_of[who], heads[nheads].x = x, heads[nheads].y = y, heads[nheads].s = s, heads[nheads].speaks = speaks;
    heads[nheads].mouth = SHUT, heads[nheads].blink = heads[nheads].hy = 0, heads[nheads].blink_at = 0;
    nheads++;
}

static const char *greeting(void) { return hour < 12 ? "Good morning" : hour < 18 ? "Good afternoon" : "Good evening"; }
static const char *when(void) { return hour < 12 ? "This morning's headlines" : hour < 18 ? "Today's headlines" : "Tonight's headlines"; }

static int side(void) { return shots[cur].kind == FINALLY ? CLOSE_UP : shots[cur].cam; }
static int panel_x(void) { return side() == RIGHT_SIDE ? 40 : side() == CLOSE_UP ? 690 : 630; }
static int panel_w(void) { return side() == CLOSE_UP ? 550 : 610; }

static void say_in_bar(const char *text, int from) { // words[0], read out in the bar
    int font = bar_font(text);
    add(said[0], fit(font, 920, 3, text));
    say(said[0], font, 34, bar_y(font, said[0]), 920, font == F_BOLD ? 51 : 36, from);
}

static void begin(uint64_t now) { // what is said, and by whom
    const Shot *s = &shots[cur];
    char *p = said[0];
    int night = cast_of[0] < 0, n;
    shot_at = now, nwords = nheads = 0, pin = pin_r = ring = 0;
    said[0][0] = said[1][0] = said[2][0] = 0;
    if (s->kind == HELLO) {
        if (night) add(p, "The studio is empty until 6 AM. Here is the news, without the chatter."), say(p, F_BOLD, 34, LOW_Y + 48, 920, 51, 300);
        else {
            add(add(add(add(p, greeting()), ". I'm "), news_name(cast_of[0])), ".");
            add(add(add(said[1], "And I'm "), news_name(cast_of[1])), ". Here is the news.");
            say(p, F_BOLD, 34, LOW_Y + 48, 920, 51, 500), say(said[1], F_BOLD, 34, LOW_Y + 99, 920, 51, 2700);
        }
        seat(0, 400, 280, .92f, night ? -1 : 0), seat(1, 880, 280, .92f, night ? -1 : 1);
    }
    if (s->kind == TOP || s->kind == FINALLY) {
        int x = panel_x() + 30, w = panel_w() - 60;
        add(p, fit(F_UI, w, 6, story()->more[0] ? story()->more : story()->text));
        say(p, F_UI, x, 274, w, 44, 600);
        if (side() == CLOSE_UP) seat(s->who, 350, 330, 1.32f, 0);
        else seat(s->who, side() == RIGHT_SIDE ? 970 : 310, 300, 1.05f, 0);
    }
    if (s->kind == OUTSIDE) {
        char w[SAY] = "";
        weather_say(w, sizeof w);
        say_in_bar(w, 500);
        if (!night) seat(2, 420, 250, 1.f, 0);
    }
    if (s->kind == QUICK) { // one reads the headline, the other one adds to it
        say_in_bar(story()->text, 300);
        if (story()->more[0]) add(said[1], fit(F_UI, 420, 6, story()->more)), say(said[1], F_UI, 430, 254, 420, 44, 900 + len_of(said[0]) * 1000 / LETTERS);
        for (int i = 0; i < 2; i++) seat(i, i ? 1070 : 210, 280, .92f, night ? -1 : i == s->who ? 0 : nwords - 1 ? 1 : -1);
    }
    if (s->kind == WORLD) {
        int at = place_of(story());
        eye_from_x = eye_x, eye_from_y = eye_y;
        eye_to_x = (float)(places[at].lon + 180) / 2, eye_to_y = (float)(84 - places[at].lat) / 2;
        if (!s->n) eye_from_x = eye_to_x - 14, eye_from_y = 28;
        while (eye_to_x - eye_from_x > WORLD_W / 2) eye_from_x += WORLD_W; // the short way round
        while (eye_from_x - eye_to_x > WORLD_W / 2) eye_from_x -= WORLD_W;
        eye_x = eye_from_x, eye_y = eye_from_y;
        add(p, fit(F_UI, 460, 8, story()->more)), say(p, F_UI, 750, 180, 460, 44, 2600);
    }
    if (s->kind == ROADS) {
        news_jams(&n);
        if (map_step == 3 && map_painted != 3) paint_map();
    }
    if (s->kind == GOODBYE) {
        static const char *const bye[4] = {"That's the news. Thanks for watching.", "And that's how things stand.", "That's all from us for now.", "That's our show. Take care out there."};
        add(p, night ? "The anchors are back at 6 AM. Good night." : bye[run % 4]);
        say(p, F_BOLD, 34, LOW_Y + 48, 920, 51, 400);
        if (!night) {
            char *q = add(said[1], after < 0 ? "Sleep well. We're back at 6 AM." : "Next shift: ");
            if (after >= 0) {
                int at = 6 + ((hour - 6) / 3 + 1) * 3;
                q = add(add(q, news_name(after)), ", from ");
                add(put_num(q, (unsigned)((at + 11) % 12 + 1), 1), at < 12 ? " AM." : " PM.");
            }
            say(said[1], F_BOLD, 34, LOW_Y + 99, 920, 51, 5200);
        }
        seat(0, 400, 280, .92f, night ? -1 : 0), seat(1, 880, 280, .92f, night ? -1 : 1);
    }
    if (s->kind == HELLO || s->kind == TOP || s->kind == OUTSIDE || s->kind == QUICK || s->kind == FINALLY || s->kind == GOODBYE) paint_back(s->kind);
    for (int i = 0; i < nheads; i++) heads[i].blink_at = now + S(1.1) + S(.9) * i;
}

// The small moment at the end: a sip, straightening papers, or a wave. A new one each show.
static int moment(uint64_t now) { // how far along, 0 to 24
    if (shots[cur].kind != GOODBYE || cast_of[0] < 0 || now < shot_at + S(3.2)) return 0;
    int step = (int)((now - shot_at - S(3.2)) / 90000);
    return step > 24 ? 0 : step;
}
static int moment_was;

static void act(void) {
    int m = moment_was, what = run % 3;
    float up = (float)(m < 6 ? m : m < 18 ? 6 : 24 - m) / 6;
    if (what == 0) { // the other one drinks coffee
        float x = 985 - 62 * up, y = 500 - 150 * up;
        if (m) gfx_line(1040, 560, x + 34, y + 26, 46, 0x2a2f44, 255);
        gfx_round((int)x - 26, (int)y - 24, 52, 58, 10, 0xffffff, 255), gfx_round((int)x + 20, (int)y - 10, 24, 30, 12, 0xffffff, 255), gfx_round((int)x + 24, (int)y - 4, 14, 18, 7, 0x2a2f44, 255);
        gfx_round((int)x - 12, (int)y - 6, 24, 20, 6, RED, 255);
    } else if (what == 1) { // papers, tapped on the desk
        int y = 490 - (m && m < 20 && m % 4 < 2 ? 14 : 0), x = 330;
        for (int i = 0; i < 3; i++) gfx_round(x + i * 5, y - i * 3, 140, 66, 4, i == 2 ? 0xffffff : 0xcfd8ea, 255);
        for (int i = 0; i < 4; i++) gfx_fill(x + 26, y + 8 + i * 11, 88 - i % 2 * 24, 4, 0x9fb4d8, 255);
    } else if (m) { // a wave
        float x = 236 + (float)(m % 4 < 2 ? -16 : 16), y = 560 - 270 * up;
        gfx_line(262, 540, 240, y + 60, 50, 0x2a2f44, 255);
        gfx_round((int)x - 24, (int)y - 20, 50, 56, 22, 0xe3b088, 255);
        for (int i = 0; i < 4; i++) gfx_line(x - 16 + (float)i * 12, y - 6, x - 22 + (float)i * 15, y - 42, 11, 0xe3b088, 255);
    }
}

static void desk(int x) { gfx_round(x, 528, W - 2 * x, 120, 26, 0x0d2150, 255), gfx_round(x, 528, W - 2 * x, 14, 7, 0x5fa8ff, 255); }
static void words_now(uint32_t c) { for (int i = 0; i < nwords; i++) wrap(words[i].font, words[i].x, words[i].y, words[i].w, words[i].lh, words[i].text, c, words[i].until, 0); }

enum { STRIP = 160 }; // rain is drawn anew a strip at a time
static uint32_t strip_at[W / STRIP]; // when each was drawn, ms into the shot

static void rain(void) {
    int code = weather_code(), snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    if (code < 51) return;
    for (int s = gfx_left / STRIP; s * STRIP < gfx_right; s++) for (int i = 0; i < 7; i++) {
        uint32_t k = (uint32_t)(s * 7 + i) * 2654435761u;
        int x = s * STRIP + 6 + (int)(k >> 8) % (STRIP - 24), y = (int)((k >> 16) + strip_at[s] * (snow ? 9u + k % 5 : 62u + k % 23) / 100) % (VIEW_H + 60) - 40;
        if (snow) gfx_round(x, y, 11, 11, 5, 0xffffff, 220);
        else gfx_line((float)x + 9, (float)y, (float)x, (float)y + 30, 3, 0xbfdcff, 170);
    }
}

static int reveal; // how many parts of the forecast are up

static void paint(uint64_t now) { // the whole picture, as far as the clip lets it
    const Shot *s = &shots[cur];
    int what = s->story >= 0 ? topic(story()) : 0, below = 1, night = cast_of[0] < 0;
    if (gfx_top < TICK_Y || s->kind == TITLE) switch (s->kind) {
    case TITLE: {
        below = 0;
        outdoors(H - 90, 150);
        gfx_fill(0, H - 90, W, 90, 0x0c1530, 255);
        gfx_fill(0, 300, W, 190, NAVY, 215);
        gfx_fill(0, 300, W, 6, RED, 255), gfx_fill(0, 484, W, 6, RED, 255);
        gfx_round(150, 340, 144, 112, 22, 0xffffff, 255), gfx_round(162, 352, 120, 88, 14, RED, 255); // the frame
        gfx_round(236, 364, 22, 22, 11, 0xffffff, 255), gfx_line(180, 426, 210, 392, 10, 0xffffff, 255), gfx_line(210, 392, 244, 426, 10, 0xffffff, 255);
        int x = gfx_text(F_TITLE, 330, 432, LEFT, "picoframe ", 0xffffff, 255);
        gfx_text(F_TITLE, x, 432, LEFT, "news", AMBER, 255);
        Clock c;
        plat_clock(&c);
        char d[40];
        date_text(&c, d);
        int dw = gfx_text_w(F_DATE, d) + 60;
        gfx_round(W / 2 - dw / 2, 510, dw, 84, 20, NAVY, 215);
        gfx_text(F_DATE, W / 2, 570, CENTER, d, 0xffffff, 255);
        break;
    }
    case HELLO: case GOODBYE:
        copy_from(back_px, TICK_Y);
        person(0), person(1);
        desk(60);
        if (s->kind == GOODBYE && !night) act();
        lower(s->kind == HELLO ? "picoframe news" : "Goodbye", "");
        words_now(0x101a30);
        break;
    case TEASE: {
        gfx_gradient(gfx_mix(shade(what), 0x05070f, 90), shade(what));
        for (int i = 0; i < 7; i++) gfx_line((float)(i * 260 - 300), 720, (float)(i * 260 + 60), -20, 46, 0xffffff, 10);
        icon(what, 1010, 270, 2.3f);
        gfx_text(F_UI, 60, 96, LEFT, when(), AMBER, 255);
        for (int i = 0; i < 3; i++) gfx_round(60 + i * 74, 118, 60, 8, 4, 0xffffff, i <= s->n ? 255 : 70);
        int f = height(F_BOLD, 640, story()->text) > 6 ? F_UI : F_BOLD;
        wrap(f, 60, 206, 640, f == F_BOLD ? 60 : 46, story()->text, 0xffffff, 1000, 0);
        lower("Coming up", story()->from);
        break;
    }
    case TOP: case FINALLY: {
        copy_from(back_px, TICK_Y);
        person(0);
        int x = panel_x(), w = panel_w();
        if (inside(x, 36, w, 510)) {
            gfx_round(x, 36, w, 510, 28, NAVY, 235);
            gfx_round(x + 14, 50, w - 28, 170, 18, shade(what), 255);
            icon(what, (float)x + (float)w / 2, 135, .95f);
        }
        words_now(0xffffff);
        lower(s->kind == TOP ? story()->from : "And finally", story()->text);
        break;
    }
    case OUTSIDE:
        copy_from(back_px, TICK_Y);
        if (nheads) {
            person(0);
            gfx_round(230, 480, 380, 160, 20, 0x1f3f7a, 255); // a warm coat
            gfx_line(560, 560, 470, 420, 44, 0x1f3f7a, 255), gfx_round(442, 376, 46, 56, 20, 0xe3b088, 255); // the hand
            gfx_line(464, 420, 462, 352, 16, 0x15171c, 255), gfx_round(442, 316, 42, 50, 20, 0x2a2f38, 255), gfx_fill(436, 366, 54, 26, RED, 255); // the microphone
            if (weather_code() >= 51) { // an umbrella
                gfx_line(610, 520, 610, 70, 9, 0x3a3f4a, 255);
                int t0 = gfx_top, b0 = gfx_bottom;
                gfx_clip(gfx_left, t0, gfx_right, b0 < 92 ? b0 : 92);
                gfx_round(300, 10, 560, 300, 150, RED, 255);
                gfx_clip(gfx_left, t0, gfx_right, b0);
            }
        }
        rain();
        lower("Outside right now", "");
        words_now(0x101a30);
        break;
    case FORECAST:
        gfx_gradient(0x14386e, 0x3d86c4);
        gfx_text(F_DATE, 60, 84, LEFT, "The forecast", 0xffffff, 255);
        weather_row(W / 2, 170);
        if (reveal > 0) gfx_round(40, 250, W - 80, 170, 28, NAVY, 130), weather_hours(60, 262, W - 120);
        if (reveal > 1) gfx_round(40, 440, LOGO_X - 60, 190, 28, NAVY, 130), weather_days(60, 456, LOGO_X - 100);
        break;
    case QUICK:
        copy_from(back_px, TICK_Y);
        person(0), person(1);
        desk(16);
        if (inside(400, 40, 480, 470)) {
            gfx_round(400, 40, 480, nwords > 1 ? 470 : 168, 28, NAVY, 235);
            gfx_round(412, 52, 456, 144, 18, shade(what), 255);
            gfx_text(F_BOLD, 436, 124, LEFT, "Quick hits", 0xffffff, 255);
            for (int i = 0; i < 5; i++) gfx_round(438 + i * 46, 152, 36, 8, 4, 0xffffff, i <= s->n ? 255 : 70);
            icon(what, 784, 124, .8f);
        }
        lower(story()->from, "");
        for (int i = 0; i < nwords; i++) wrap(words[i].font, words[i].x, words[i].y, words[i].w, words[i].lh, words[i].text, i ? 0xffffff : 0x101a30, words[i].until, 0);
        break;
    case ROADS: {
        int n;
        const Jam *j = news_jams(&n);
        if (map_painted) copy_from(map_px, LOW_Y);
        else gfx_gradient(0x1c3b36, 0x163a63);
        pins();
        gfx_round(24, 24, 190, 60, 16, NAVY, 230), gfx_text(F_UI, 119, 66, CENTER, "Traffic", 0xffffff, 255);
        lower(n > 0 ? j[pin < n ? pin : 0].from : "Highways", n > 0 ? j[pin < n ? pin : 0].text : "No trouble reported on the highways nearby.");
        break;
    }
    case WORLD: {
        int at = place_of(story());
        globe();
        if (ring) {
            if (inside(440 - 60, 280 - 60, 120, 120)) gfx_round(451 - ring, 291 - ring, 2 * ring, 2 * ring, ring, 0xff5a5a, 90), gfx_round(451 - 15, 291 - 15, 30, 30, 15, 0xffffff, 255), gfx_round(451 - 10, 291 - 10, 20, 20, 10, RED, 255);
            int w = gfx_text_w(F_UI, places[at].label) + 40;
            gfx_round(451 - w / 2, 342, w, 52, 14, 0xffffff, 255), gfx_text(F_UI, 451, 380, CENTER, places[at].label, 0x101a30, 255);
            if (story()->more[0]) gfx_round(720, 40, 520, 490, 28, NAVY, 225), gfx_fill(750, 124, 90, 4, RED, 255);
            else gfx_round(720, 40, 520, 100, 28, NAVY, 225); // only who says it
            gfx_text(F_UI, 750, 104, LEFT, story()->from, AMBER, 255);
        }
        words_now(0xffffff);
        lower("Around the world", story()->text);
    } break;
    }
    if (!below) return;
    if (gfx_bottom > TICK_Y) news_ticker(now);
    if (inside(LOGO_X, LOGO_Y - 40, W - LOGO_X, H - LOGO_Y + 40)) clock_chip(), news_logo();
}

static void stir(uint64_t now) { // what has moved since: asks for those parts
    const Shot *s = &shots[cur];
    int ms = (int)((now - shot_at) / 1000), at[3] = {0, 0, 0};
    for (int i = 0; i < nwords; i++) {
        Words *w = &words[i];
        int len = len_of(w->text), upto = (ms - w->from) * LETTERS / 1000, word, a = 0, b = 0;
        at[i] = ms < w->from || upto > len ? -1 : upto;
        if (ms < w->from || !len) continue;
        word = upto > len ? len : upto;
        while (word > 0 && (word == len || w->text[word - 1] != ' ')) word--;
        if (word == w->until) continue;
        int l = gfx_left, t = gfx_top, r = gfx_right, q = gfx_bottom;
        gfx_clip(0, 0, 0, 0), wrap(w->font, w->x, w->y, w->w, w->lh, w->text, 0, w->until, &a), wrap(w->font, w->x, w->y, w->w, w->lh, w->text, 0, w->until = word, &b), gfx_clip(l, t, r, q);
        redraw(w->x - 4, w->y + a * w->lh - 48, w->w + 12, 64 + (b - a) * w->lh);
    }
    static uint64_t head_at;
    if (now >= head_at || now + S(1) < head_at) {
        head_at = now + 80000;
        for (int i = 0; i < nheads; i++) {
            if (heads[i].who < 0) continue;
            int k = heads[i].speaks >= 0 ? at[heads[i].speaks] : -1, mouth = k >= 0 ? news_shape(words[heads[i].speaks].text[k]) : SHUT, blink = now >= heads[i].blink_at, hy = k >= 0 && k / 6 % 2 ? 4 : 0;
            if (now >= heads[i].blink_at + 130000) heads[i].blink_at = now + S(2.1) + S(.1) * ((k + 40) * 37 % 19);
            hy = heads[i].hy + (hy > heads[i].hy) - (hy < heads[i].hy);
            if (mouth == heads[i].mouth && blink == heads[i].blink && hy == heads[i].hy) continue;
            heads[i].mouth = mouth, heads[i].blink = blink, heads[i].hy = hy;
            float z = heads[i].s;
            redraw((int)(heads[i].x - 152 * z), (int)(heads[i].y - 156 * z), (int)(304 * z), (int)(350 * z));
        }
    }
    int m = moment(now);
    if (m != moment_was) moment_was = m, run % 3 == 0 ? redraw(890, 280, 260, 270) : run % 3 == 1 ? redraw(320, 470, 170, 100) : redraw(180, 230, 130, 330);
    if (s->kind == OUTSIDE && weather_code() >= 51) {
        static int turn;
        turn = (turn + 1) % (W / STRIP);
        strip_at[turn] = (uint32_t)ms;
        redraw(turn * STRIP, 0, STRIP, LOW_Y);
    }
    if (s->kind == FORECAST) {
        int r = (ms > 2500) + (ms > 8000);
        if (r != reveal) reveal = r, redraw(0, 240, W, TICK_Y - 240);
    }
    if (s->kind == ROADS) {
        int n, each;
        const Jam *j = news_jams(&n);
        each = n > 0 ? s->len / n : s->len;
        int p = n > 0 ? ms / each % n : 0, r = 20 + ms / 60 % 24;
        if (n > 0 && p != pin) pin = p, redraw(0, 0, W, TICK_Y);
        else if (n > 0 && r != pin_r) {
            pin_r = r;
            redraw((int)map_x(j[p].lon - news_thousandths(weather_at(1))) - 46, (int)map_y(j[p].lat - news_thousandths(weather_at(0))) - 46, 92, 92);
        }
    }
    if (s->kind == WORLD) {
        if (ms < 2200) {
            float t = (float)ms / 2200, e = t * t * (3 - 2 * t);
            eye_x = eye_from_x + (eye_to_x - eye_from_x) * e, eye_y = eye_from_y + (eye_to_y - eye_from_y) * e;
            redraw(0, 0, W, LOW_Y);
        } else if (!ring) eye_x = eye_to_x, eye_y = eye_to_y, ring = 20, redraw(0, 0, W, LOW_Y);
        else {
            int r = 18 + ms / 60 % 26;
            if (r != ring) ring = r, redraw(451 - 46, 291 - 46, 92, 92);
        }
    }
    static int minute;
    Clock c;
    plat_clock(&c);
    if (c.min != minute && s->kind != TITLE) minute = c.min, redraw(LOGO_X, LOGO_Y - 40, W - LOGO_X, 40);
}

static void on_duty(void) {
    Clock c;
    plat_clock(&c);
    int who = news_who(&c);
    hour = c.hour;
    cast_of[0] = who;
    cast_of[1] = who < 0 ? -1 : (who + 1 + run % 2 * 6) % ANCHORS; // the neighbor on either side in the cast: not the same two each time
    cast_of[2] = who < 0 ? -1 : (who + 3 + run % 2 * 2) % ANCHORS;
    c.hour += 3 - c.hour % 3;
    after = c.hour > 21 ? -1 : news_who(&c);
}

static void start(uint64_t now) {
    on_duty(), write_show();
    cur = 0, begin(now);
    wipe_x = W + BAR;
    redraw_all();
}

void show_open(uint64_t now) {
    reveal = moment_was = 0;
    start(now);
}

int show_minutes(void) { // of this show, in ms
    int n = 0;
    for (int i = 0; i < shot_count; i++) n += shots[i].len;
    return n;
}

int show_draw(uint64_t now, int force) {
    int n;
    news_fetch(now), fetch_map(now);
    if (now >= shot_at + (uint64_t)shots[cur].len * 1000) {
        news_stories(&n);
        int next = cur + 1, was = shots[cur].kind;
        if (next < shot_count && shots[next].kind == ROADS && (news_jams(&n), n < 0)) next++; // nothing known, or not our state
        if (next < shot_count) cur = next;
        else run++, on_duty(), write_show(), cur = 0;
        reveal = moment_was = 0;
        begin(now);
        wipe_x = 0; // the new picture comes in from the left, behind a bar
        if (was == QUICK && shots[cur].kind == QUICK) wipe_x = W + BAR, redraw_all(); // the same two go on
    } else if (cur < 2 && !npicked && now > shot_at + S(1)) { // it began before the news were here
        if (news_stories(&n), n) write_show();
    }
    if (force) wipe_x = W + BAR;
    if (wipe_x < W + BAR) {
        int from = wipe_x > BAR ? wipe_x - BAR : 0, to = (int)((now - shot_at) * (W + BAR) / WIPE);
        if (to <= wipe_x) return 0;
        redraw_next(1); // nothing else is asked for until it is there
        wipe_x = to > W + BAR ? W + BAR : to;
        gfx_clip(from, 0, wipe_x, H);
        if (gfx_right > gfx_left) paint(now);
        if (wipe_x < W + BAR) {
            gfx_fill(wipe_x - BAR, 0, BAR, H, RED, 255);
            gfx_fill(wipe_x - 16, 0, 16, H, 0xffffff, 255);
        }
        return 1;
    }
    static uint64_t stirred;
    if (now != stirred) stirred = now, stir(now);
    int moved = shots[cur].kind == TITLE ? seen_px : news_roll(now);
    if (!redraw_next(force)) {
        if (moved == seen_px) return 0;
        gfx_clip(0, TICK_Y + 4, LOGO_X, H);
    }
    if (gfx_bottom == H && gfx_left == 0 && gfx_right >= LOGO_X) seen_px = moved;
    paint(now);
    return 1;
}
