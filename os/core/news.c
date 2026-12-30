// Today's headlines, read by a news anchor who moves the mouth to the letters. Eight of them take turns. The
// headlines are from four feeds, fetched only while this shows, with the forecast and the traffic in between. A small part of the picture changes at a time: the head, a line, the ticker.
#include "app.h"
#include "gfx.h"
#include "http.h"
#include "json.h"
#include "news.h"
#include "plat.h"

enum { FEEDS = 4, EACH = 10 };
static const struct { const char *name, *url; } feeds[FEEDS] = {
    {"Google News", "https://news.google.com/rss?hl=en-US&gl=US&ceid=US:en"}, {"BBC News", "https://feeds.bbci.co.uk/news/rss.xml"},
    {"NPR", "https://feeds.npr.org/1001/rss.xml"}, {"Hacker News", "https://news.ycombinator.com/rss"}};
static Story list[FEEDS * EACH], fresh[FEEDS][EACH];
static int stories, got[FEEDS];
static int request, feed, news_come; // feed: the one being fetched
static uint64_t next_at, asked_at;

// The road alerts of Washington State's Department of Transportation. They come for the whole state, and are
// sorted out here: nobody is told where the frame is. A frame that is elsewhere has no traffic.
#define ROADS "https://data.wsdot.wa.gov/arcgis/rest/services/TravelInformation/TravelInfoRoadAlerts/FeatureServer/0/query?where=1%3D1&outSR=4326&f=json" \
    "&outFields=EventCategoryDescription,EventCategoryTypeDescription,EventPriorityID,Road,RoadDirection,HeadlineMessage,LastModifiedDate"
enum { JAMS = 3, NEAR = 25, ROADS_EVERY = 600000000 }; // NEAR in km
static Jam jams[JAMS];
static int jam_count, roads_asked; // roads_asked: the request is for these
static uint64_t roads_at, roads_came; // when to ask again, and when they came; 0: not yet

// ---- fetching ------------------------------------------------------------

static int slen(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}
static void copy(char *to, const char *s, int size) {
    int n = 0;
    for (; s[n] && n < size - 1; n++) to[n] = s[n];
    to[n] = 0;
}

static int begins(const char *s, const char *with) {
    while (*with) if (*s++ != *with++) return 0;
    return 1;
}

static const char *find(const char *s, const char *end, const char *what) { // 0 if it is not before end
    for (; s < end && *s; s++) if (*s == *what && begins(s, what)) return s;
    return 0;
}

static int letter(unsigned v, char *out) { // as plain letters: how many
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    const char *s = "";
    if (v == '\n' || v == '\t' || v == 0xa0) v = ' ';
    if (v >= ' ' && v < 127) return *out = (char)v, 1;
    if (v >= 0xc0 && v < 0x100) return *out = latin[v - 0xc0], 1;
    if (v == 0x2018 || v == 0x2019) s = "'";
    if (v == 0x201c || v == 0x201d) s = "\"";
    if (v >= 0x2010 && v <= 0x2015) s = "-";
    if (v == 0x2026) s = "...";
    if (v == 0xa3) s = "GBP ";
    if (v == 0x20ac) s = "EUR ";
    int n = 0;
    while (s[n]) out[n] = s[n], n++;
    return n;
}

static const char *one(const char *s, const char *end, unsigned *v) { // a letter in UTF-8 or as &name;
    static const struct { const char *name; char c; } names[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&nbsp;", ' '}};
    unsigned char c = (unsigned char)*s++;
    *v = c;
    if (c == '&') {
        for (int i = 0; i < 6; i++) if (begins(s - 1, names[i].name)) {
            *v = (unsigned char)names[i].c;
            while (*s++ != ';') {}
            return s;
        }
        if (*s != '#') return s;
        int hex = (s[1] | 32) == 'x';
        const char *p = s + 1 + hex;
        unsigned n = 0;
        for (int i = 0; i < 7 && p < end; i++, p++) {
            char d = (char)(*p | 32);
            if (*p >= '0' && *p <= '9') n = n * (hex ? 16 : 10) + (unsigned)(*p - '0');
            else if (hex && d >= 'a' && d <= 'f') n = n * 16 + (unsigned)(d - 'a' + 10);
            else break;
        }
        if (p < end && *p == ';') return *v = n, p + 1;
        return s;
    }
    if (c < 0x80) return s;
    int more = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
    *v = more ? c & (0x3fu >> more) : 0;
    for (; more && s < end && ((unsigned char)*s & 0xc0) == 0x80; more--) *v = *v << 6 | ((unsigned char)*s++ & 0x3f);
    return s;
}

static void clean(const char *s, const char *end, char *out, int size) { // cut after a word if it is too long
    int n = 0;
    if (begins(s, "<![CDATA[")) s += 9;
    while (s < end && *s && !begins(s, "]]>")) {
        unsigned v;
        char t[5];
        s = one(s, end, &v);
        int k = letter(v, t);
        if (k && t[0] == ' ' && (!n || out[n - 1] == ' ')) continue;
        if (n + k > size - 5) {
            while (n && out[n - 1] != ' ') n--;
            while (n && out[n - 1] == ' ') n--;
            for (int i = 0; i < 3; i++) out[n++] = '.';
            break;
        }
        for (int i = 0; i < k; i++) out[n++] = t[i];
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
}

static void plainer(char *s);
static void shorter(char *s, int most);

static int read_feed(const char *s, int size, int f) { // how many stories
    const char *end = s + size;
    int n = 0;
    while (n < EACH && (s = find(s, end, "<item"))) {
        const char *stop = find(s, end, "</item>"), *a = find(s, stop ? stop : end, "<title>"), *b = a ? find(a, stop ? stop : end, "</title>") : 0;
        if (!stop || !b) break;
        Story *t = &fresh[f][n];
        static char whole[TEXT + FROM + 40];
        clean(a + 7, b, whole, sizeof whole);
        int len = 0, cut = -1, k = 0;
        for (; whole[len]; len++) if (f == 0 && begins(whole + len, " - ")) cut = len; // Google puts the paper at the end
        const char *from = cut > 0 && len - cut - 3 < FROM ? whole + cut + 3 : feeds[f].name;
        for (; from[k] && k < FROM - 1; k++) t->from[k] = from[k];
        t->from[k] = 0;
        if (cut > 0 && from != feeds[f].name) whole[cut] = 0;
        clean(whole, whole + sizeof whole, t->text, TEXT); // again: some feeds write &amp;#39;
        t->more[0] = 0;
        a = f == 1 || f == 2 ? find(s, stop, "<description>") : 0, b = a ? find(a, stop, "</description>") : 0; // the others have none
        if (b) {
            static char tidy[600];
            clean(a + 13, b, tidy, sizeof tidy), plainer(tidy), clean(tidy, tidy + sizeof tidy, tidy, sizeof tidy), shorter(tidy, 215);
            copy(t->more, tidy, SAY);
        }
        n += t->text[0] != 0;
        s = stop;
    }
    return n;
}

static void mix(void) { // the first of each, then the second of each
    stories = 0;
    for (int i = 0; i < EACH; i++) for (int f = 0; f < FEEDS; f++) if (i < got[f]) list[stories++] = fresh[f][i];
    news_come = 1;
}

static int thousandths(const char *v) { // 47.6 is 47600
    int minus = v && *v == '-', n = 0, digits = 0;
    if (!v) return 0;
    for (v += minus; *v >= '0' && *v <= '9' && n < 1000; v++) n = n * 10 + *v - '0';
    if (*v == '.') for (v++; digits < 3 && *v >= '0' && *v <= '9'; digits++, v++) n = n * 10 + *v - '0';
    for (; digits < 3; digits++) n *= 10;
    return minus ? -n : n;
}

static int in_washington(void) {
    int lat = thousandths(weather_at(0)), lon = thousandths(weather_at(1));
    return lat > 45500 && lat < 49050 && lon > -124900 && lon < -116900;
}

static int away(int lat, int lon) { // km
    int home = thousandths(weather_at(0));
    float a = (float)home / 57296, dy = (float)(lat - home) * .1112f, dx = (float)(lon - thousandths(weather_at(1))) * .1112f * (1 - a * a / 2 + a * a * a * a / 24);
    float d = dx * dx + dy * dy;
    return d > 1e8f ? 10000 : (int)__builtin_sqrtf(d);
}

static void plainer(char *s) { // out go the tags, and dashes that were damaged on their way
    char *to = s;
    while (*s) {
        if (*s == '<') {
            while (*s && *s != '>') s++;
            if (*s) s++;
            *to++ = ' '; // there was a '<' at least
        } else if (begins(s, "?-\"")) *to++ = '-', s += 3;
        else *to++ = *s++;
    }
    *to = 0;
}

static void shorter(char *s, int most) { // whole sentences, as many as fit
    int n = slen(s), cut = 0;
    if (n <= most) return;
    for (int i = 20; i < most; i++) if (s[i] == '.' && s[i + 1] == ' ' && s[i - 1] >= 'a' && s[i - 1] <= 'z' && s[i - 2] >= 'a' && s[i - 2] <= 'z' && s[i - 3] >= 'a' && s[i - 3] <= 'z') cut = i + 1; // not after "Dec."
    if (cut) { s[cut] = 0; return; }
    for (n = most - 3; n > 0 && s[n] != ' '; n--) {}
    copy(s + n, "...", 4);
}

static int read_roads(const char *s) { // 0 if this is not a list of alerts
    const char *f = json_member(s, "features");
    if (!f || *f != '[') return 0;
    jam_count = 0;
    for (f = json_blank(f + 1); *f == '{';) {
        const char *a = json_member(f, "attributes"), *g = json_member(f, "geometry"), *v;
        static char said[700], tidy[700];
        char kind[24] = "", group[16] = "", road[20] = "", way[20] = "", when[11] = "";
        if (a && g) {
            if ((v = json_member(a, "EventCategoryDescription"))) json_text(v, kind, sizeof kind);
            if ((v = json_member(a, "EventCategoryTypeDescription"))) json_text(v, group, sizeof group);
            if ((v = json_member(a, "Road"))) json_text(v, road, sizeof road);
            if ((v = json_member(a, "RoadDirection"))) json_text(v, way, sizeof way);
            if ((v = json_member(a, "LastModifiedDate"))) for (int i = 0; i < 10 && v[i] >= '0' && v[i] <= '9'; i++) when[i] = v[i]; // without the thousandths
            said[0] = 0;
            if ((v = json_member(a, "HeadlineMessage"))) json_text(v, said, sizeof said);
            const char *x = json_member(g, "x"), *y = json_member(g, "y");
            int km = x && y ? away(thousandths(y), thousandths(x)) : 10000, first = begins(group, "Incident") && !begins(kind, "Special"); // those are planned
            uint32_t changed = (uint32_t)json_number(when), today = plat_utc();
            // Trouble first, then what matters most, then what is nearest. Nothing that has been so for two months.
            int rank = (first ? 0 : 1000) + (int)(json_number(json_member(a, "EventPriorityID")) & 15) * 50 + km;
            if (said[0] && km <= NEAR && !begins(kind, "Rest Area") && today < changed + 60 * 86400) {
                plainer(said), clean(said, said + sizeof said, tidy, sizeof tidy), shorter(tidy, SAY - 20);
                int at = jam_count < JAMS ? jam_count : JAMS, again = 0;
                for (int i = 0; i < jam_count; i++) again |= begins(jams[i].text, tidy);
                if (!again && tidy[0]) {
                    while (at && jams[at - 1].rank > rank) {
                        if (at < JAMS) jams[at] = jams[at - 1];
                        at--;
                    }
                    if (at < JAMS) {
                        copy(jams[at].text, tidy, SAY), copy(jams[at].from, road, FROM), jams[at].rank = rank, jams[at].lat = thousandths(y), jams[at].lon = thousandths(x);
                        if (way[0] && way[0] != 'B') copy(jams[at].from + slen(jams[at].from), " ", 2), copy(jams[at].from + slen(jams[at].from), way, FROM - slen(jams[at].from));
                        if (jam_count < JAMS) jam_count++;
                    }
                }
            }
        }
        f = json_blank(json_after(f));
        if (*f != ',') break;
        f = json_blank(f + 1);
    }
    return 1;
}

static void complain(const char *who, int failed) {
    static char b[160];
    copy(b, "news: nothing from ", sizeof b), copy(b + slen(b), who, 40);
    copy(b + slen(b), failed ? ": " : ": status ", 20);
    if (failed) copy(b + slen(b), http_why, 60);
    else put_num(b + slen(b), (unsigned)http_status, 1);
    plat_log(b);
}

static void poll(uint64_t now) {
    int joined;
    if (request) {
        int s = http_state(request), good = s == HTTP_DONE && http_status == 200;
        // One that does not answer takes 20 s to give up. Until then, what there is.
        if (!roads_asked && !stories && feed && now > asked_at + 4000000) {
            for (int f = 0; f < feed; f++) if (got[f]) { mix(); break; }
        }
        if (s == HTTP_BUSY) return;
        request = 0;
        if (roads_asked) {
            roads_asked = 0, roads_at = now + ROADS_EVERY;
            if (good && read_roads(http_body)) roads_came = now;
            else complain("the roads", s == HTTP_FAILED);
            return;
        }
        int n = good ? read_feed(http_body, http_size, feed) : 0;
        if (n) got[feed] = n; // otherwise the old ones stay
        else complain(feeds[feed].name, s == HTTP_FAILED);
        if (++feed < FEEDS) return;
        feed = 0;
        int all = 0;
        for (int f = 0; f < FEEDS; f++) all += got[f];
        next_at = now + (n || all ? 1200000000 : 30000000);
        if (all) mix(), plat_log("news: the headlines are here");
        return;
    }
    int roads = !feed && now < next_at; // when the headlines are done
    if ((roads && (now < roads_at || !in_washington())) || !http_idle()) return;
    plat_network(&joined);
    if (!joined || !plat_utc()) {
        *(roads ? &roads_at : &next_at) = now + 1000000;
        return;
    }
    web_lost();
    if (!roads && !feed) asked_at = now;
    roads_asked = roads;
    request = http_get(roads ? ROADS : feeds[feed].url);
}

// ---- the anchor ----------------------------------------------------------

static int shape(char c) { // of the mouth
    c |= 32;
    if (c == 'a' || c == 'i') return OPEN;
    if (c == 'e' || c == 's' || c == 'z' || c == 'y') return WIDE;
    if (c == 'o' || c == 'u' || c == 'w' || c == 'q') return ROUND;
    if (c == 'm' || c == 'b' || c == 'p' || c < 'a' || c > 'z') return SHUT;
    return SMALL;
}

enum { BOB, SIDE, CURLS, SHORT, LONG, PART, WAVES, CROP }; // hair
static const struct { const char *name; uint32_t skin, shade, hair, suit, lapel, shirt, tie, lips; char style, beard; } cast[ANCHORS] = { // tie 0: a necklace
    {"Hana", 0xf0c8a0, 0xd3a47a, 0x17141a, 0x8a2f4e, 0xa33f61, 0xfff4ea, 0, 0xc4505a, BOB, 0},
    {"Marcus", 0x7a4a2e, 0x5c351f, 0x17110f, 0x3a4250, 0x4c5668, 0xffffff, 0xe0a030, 0x8a4238, SHORT, 1},
    {"Claire", 0xf4cfb4, 0xd7a688, 0xd9a955, 0x1f6b6b, 0x2b8583, 0xffffff, 0, 0xcf5560, LONG, 0},
    {"Omar", 0xc98f62, 0xa8714a, 0x1d1613, 0x1f3d36, 0x2d574d, 0xffffff, 0x7fc4a4, 0x9c5448, CROP, 2},
    {"Maya", 0x8a5636, 0x6b3f25, 0x1c1210, 0x5a3a94, 0x7050b0, 0xfff4ea, 0, 0xa83c4c, CURLS, 0},
    {"Kenji", 0xeabf94, 0xc99a6c, 0x1a1719, 0x2b2f3d, 0x3d4356, 0xdfeaff, 0x3f7fd0, 0xb0625a, SIDE, 0},
    {"Layla", 0xd6a077, 0xb57f57, 0x2c1a14, 0xb8543a, 0xcf6a4c, 0xfff4ea, 0, 0xb8434e, WAVES, 0},
    {"Tom", 0xe3b088, 0xc48e68, 0x3b2620, 0x22345c, 0x2f4576, 0xffffff, 0xd23b46, 0xa84a4a, PART, 0}};

// Shifts of three hours from 6 in the morning, until 10 at night. There are six in a day, so
// everybody has other hours tomorrow. Nobody is there at night: -1.
int news_who(const Clock *c) {
    if (c->hour < 6 || c->hour >= 22) return -1;
    int m = c->mon + 1, y = c->year - (m < 3), day = 365 * y + y / 4 - y / 100 + y / 400 + (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + c->mday;
    return (int)((unsigned)(day * 6 + (c->hour - 6) / 3) % ANCHORS);
}

#define R(x, y, w, h, r, c) gfx_round((int)(cx + (x) * s), (int)(cy + (y) * s), (int)((w) * s + .5f), (int)((h) * s + .5f), (int)((r) * s), c, 255)
#define L(x0, y0, x1, y1, w, c) gfx_line(cx + (x0) * s, cy + (y0) * s, cx + (x1) * s, cy + (y1) * s, (w) * s, c, 255)

// cx, cy: the middle of the face. s: its size, 1 is 215 high. hx, hy: how far the head has moved.
void news_anchor(int who, float cx, float cy, float s, int mouth, int blink, float hx, float hy) {
    uint32_t skin = cast[who].skin, shade = cast[who].shade, hair = cast[who].hair, lapel = cast[who].lapel, tie = cast[who].tie;
    int style = cast[who].style, beard = cast[who].beard;
    float bx = cx, by = cy;
    cx += hx, cy += hy; // the hair behind
    if (style == CURLS) {
        static const signed char curl[13][2] = {{-98, 30}, {-116, -10}, {-112, -52}, {-88, -90}, {-52, -114}, {-10, -124}, {34, -120}, {74, -100}, {104, -66}, {116, -24}, {104, 20}, {-90, 58}, {92, 54}};
        R(-104, -112, 208, 180, 88, hair);
        for (int i = 0; i < 13; i++) R(curl[i][0] - 30, curl[i][1] - 26, 60, 60, 30, hair);
    } else if (style == LONG) R(-112, -128, 224, 290, 92, hair), L(-86, 60, -92, 168, 48, hair), L(86, 60, 92, 168, 48, hair);
    else if (style == WAVES) {
        R(-108, -128, 216, 260, 92, hair);
        for (int k = -1; k < 2; k += 2) L(k * 88, 20, k * 106, 74, 50, hair), L(k * 106, 74, k * 90, 122, 50, hair), L(k * 90, 122, k * 104, 166, 40, hair);
    } else if (style == BOB) R(-108, -128, 216, 236, 84, hair);
    else if (style == SHORT) R(-92, -112, 184, 130, 78, hair);
    else R(-99, style == CROP ? -118 : -126, 198, 170, 84, hair);
    float fx = cx, fy = cy;
    cx = bx, cy = by;
    R(-190, 160, 380, 320, 84, cast[who].suit);
    if (tie) {
        L(0, 158, 0, 262, 74, cast[who].shirt);
        R(-14, 156, 28, 30, 9, tie);
        L(0, 190, 0, 300, 24, tie);
    } else L(0, 200, 0, 300, 74, cast[who].shirt), L(-30, 158, 0, 206, 26, skin), L(30, 158, 0, 206, 26, skin);
    L(-62, 150, -22, 300, 44, lapel), L(62, 150, 22, 300, 44, lapel);
    R(-36, 80, 72, 88, 26, shade);
    if (!tie) L(-30, 158, 0, 186, 5, 0xf3d27a), L(30, 158, 0, 186, 5, 0xf3d27a), R(-8, 182, 16, 16, 8, 0xf3d27a);
    cx = fx, cy = fy;
    if (style == LONG) L(-98, 60, -96, 172, 34, hair), L(98, 60, 96, 172, 34, hair); // over the shoulders
    if (style == WAVES) for (int k = -1; k < 2; k += 2) L(k * 104, 70, k * 92, 122, 34, hair), L(k * 92, 122, k * 104, 170, 32, hair);
    if (style != BOB && style != LONG && style != WAVES) R(-104, -20, 30, 52, 15, shade), R(74, -20, 30, 52, 15, shade);
    if (beard == 2) R(-93, -30, 186, 150, 80, hair);
    R(-88, -100, 176, 212, 82, skin);
    if (beard == 2) {
        int t = gfx_top, b = gfx_bottom, edge = (int)(cy + 34 * s);
        gfx_clip(gfx_left, t > edge ? t : edge, gfx_right, b);
        R(-90, -102, 180, 216, 84, hair);
        gfx_clip(gfx_left, t, gfx_right, b);
        R(-60, 4, 120, 52, 26, skin); // the cheeks
        L(-34, 42, 0, 38, 14, hair), L(34, 42, 0, 38, 14, hair);
    }
    if (beard == 1) R(-34, 80, 68, 32, 16, hair), L(-34, 44, 34, 44, 7, hair), L(-38, 46, -34, 92, 8, hair), L(38, 46, 34, 92, 8, hair);
    if (style == PART) R(-92, -124, 184, 62, 31, hair), L(-76, -76, -20, -84, 34, hair), L(76, -80, 80, -58, 22, hair);
    if (style == SIDE) R(-92, -126, 184, 58, 29, hair), L(-30, -96, 70, -70, 34, hair), L(-78, -84, -84, -44, 18, hair), L(80, -76, 84, -44, 16, hair);
    if (style == CROP) R(-90, -118, 180, 48, 24, hair), L(-82, -84, -86, -30, 14, hair), L(82, -84, 86, -30, 14, hair);
    if (style == SHORT) R(-84, -112, 168, 36, 18, hair), L(-80, -84, -86, -44, 10, hair), L(80, -84, 86, -44, 10, hair);
    if (style == BOB) R(-94, -124, 188, 72, 34, hair), L(-90, -60, -94, 70, 26, hair), L(90, -60, 94, 70, 26, hair);
    if (style == CURLS) for (int i = 0; i < 5; i++) R(-92 + i * 34, -122 + (i == 0 || i == 4) * 12, 50, 46, 23, hair);
    if (style == LONG) L(-20, -104, -80, -62, 44, hair), L(-10, -106, 82, -66, 44, hair), L(-92, -50, -98, 60, 24, hair), L(92, -50, 98, 60, 24, hair);
    if (style == WAVES) L(0, -106, -78, -62, 44, hair), L(0, -106, 78, -62, 44, hair), L(-90, -50, -98, 50, 24, hair), L(90, -50, 98, 50, 24, hair);
    uint32_t brow = style == LONG ? 0xa87a3c : hair;
    for (int k = -1; k < 2; k += 2) {
        L(k * 55, -36 - (mouth == OPEN) * 4, k * 24, -37 - (mouth == OPEN) * 4, tie ? 8 : 6, brow);
        if (blink) L(k * 52, -8, k * 26, -8, 5, shade);
        else {
            R(k * 39 - 17, -21, 34, 26, 13, 0xffffff);
            R(k * 39 - 9, -17, 18, 18, 9, style == LONG ? 0x3f6f8f : 0x33201a);
            R(k * 39 - 1, -14, 6, 6, 3, 0xffffff);
            if (!tie) L(k * 32, -22, k * 46, -22, 5, 0x221a1a), L(k * 46, -22, k * 62, -20, 5, 0x221a1a), L(k * 56, -18, k * 65, -25, 4, 0x221a1a); // lashes
        }
    }
    L(0, 0, -7, 26, 6, shade), L(-7, 26, 5, 28, 6, shade);
    uint32_t lips = cast[who].lips;
    if (mouth == SHUT) L(-24, 58, 0, 63, tie ? 6 : 8, lips), L(0, 63, 24, 58, tie ? 6 : 8, lips);
    else {
        static const signed char size[5][2] = {{0, 0}, {34, 12}, {56, 18}, {28, 28}, {46, 34}};
        int w = size[mouth][0], h = size[mouth][1];
        R(-w / 2 - 4, 62 - h / 2 - 4, w + 8, h + 8, h / 2 + 4, lips);
        R(-w / 2, 62 - h / 2, w, h, h / 2, 0x5a1822);
        if (mouth == WIDE || mouth == OPEN) R(-w / 2 + 7, 62 - h / 2, w - 14, 7, 3, 0xffffff);
    }
}

static void empty_chair(float cx, float cy) {
    const float s = 1;
    R(-16, 180, 32, 140, 8, 0x0a0f1e);
    R(-112, -40, 224, 290, 58, 0x2a2430);
    R(-96, -24, 192, 258, 46, 0x3a3242);
    for (int i = 0; i < 3; i++) L(-66, 50 + i * 56, 66, 50 + i * 56, 4, 0x2a2430);
    R(-70, -84, 140, 70, 30, 0x2a2430);
    R(-58, -74, 116, 50, 22, 0x3a3242);
    R(-160, 170, 60, 26, 13, 0x1d1822), R(100, 170, 60, 26, 13, 0x1d1822);
}
#undef R
#undef L

// ---- the show ------------------------------------------------------------

enum { FACE_X = 310, FACE_Y = 300, PANEL_X = 590, PANEL_Y = 130, PANEL_W = 650, PANEL_H = 480, TEXT_X = PANEL_X + 36, TICK_Y = 716, LOGO_X = 1000, LOGO_Y = 652 };
enum { LETTERS = 15, ROLL = 110 }; // a second, and pixels a second
static struct { char text[SAY], from[FROM]; } now_on;
enum { HELLO, STORY, FORECAST, TRAFFIC };
static int kind, jam, since, turn, who; // since: headlines after the last of the others. who: is in the chair
static int story, said, words_font, line_h, mouth_was, blink_was, hy_was, minute_was;
static int item;
static uint64_t began, ends, head_at, rolling, blink_at;


// Draws the words that have begun. Returns how many lines the whole of it takes.
static int lines(int font, int draw_to, int *line_of) {
    int x = TEXT_X, line = 0, i = 0;
    while (now_on.text[i]) {
        char word[SAY];
        int n = 0, from = i;
        while (now_on.text[i] && now_on.text[i] != ' ') word[n++] = now_on.text[i++];
        word[n] = 0;
        while (now_on.text[i] == ' ') i++;
        int w = gfx_text_w(font, word);
        if (x > TEXT_X && x + w > PANEL_X + PANEL_W - 30) x = TEXT_X, line++;
        if (from <= draw_to) {
            gfx_text(font, x, PANEL_Y + 152 + line * line_h, LEFT, word, 0xffffff, 255);
            if (line_of) *line_of = line;
        }
        x += w + gfx_text_w(font, " ");
    }
    return line + 1;
}

static void on_air(int what, uint64_t now) { // now_on is filled
    kind = what, began = now, said = -1;
    ends = now + (uint64_t)slen(now_on.text) * 1000000 / LETTERS;
    int l = gfx_left, t = gfx_top, r = gfx_right, b = gfx_bottom;
    gfx_clip(0, 0, 0, 0); // only measuring
    words_font = F_DATE, line_h = 62;
    if (lines(F_DATE, -1, 0) > (kind == FORECAST ? 2 : 5)) words_font = F_UI, line_h = 46;
    gfx_clip(l, t, r, b);
}

static void tell(int which, uint64_t now) { // -1: the greeting
    static const char *const hello[3] = {"Good morning", "Good afternoon", "Good evening"};
    Clock c;
    plat_clock(&c);
    if (which < 0 || !stories) {
        char *p = now_on.text;
        if (who < 0) copy(p, "Our anchors are asleep. They are back at 6 AM.", 80);
        else {
            copy(p, hello[c.hour < 12 ? 0 : c.hour < 18 ? 1 : 2], 40);
            copy(p + slen(p), ", I'm ", 8), copy(p + slen(p), cast[who].name, 20);
            copy(p + slen(p), stories ? ". Here are today's headlines." : ". One moment please, the headlines are on their way.", 80);
        }
        copy(now_on.from, "picoframe news", FROM);
        return on_air(HELLO, now);
    }
    story = which % stories;
    copy(now_on.text, list[story].text, SAY), copy(now_on.from, list[story].from, FROM);
    on_air(STORY, now);
}

static int forecast(uint64_t now) { // 0 if there is none
    char *p = now_on.text;
    p[0] = 0;
    if (who >= 0) copy(p, "Now with the forecast! ", 40);
    if (!weather_say(p + slen(p), SAY - 40)) return 0;
    copy(now_on.from, "Forecast", FROM);
    return on_air(FORECAST, now), 1;
}

static int traffic(int which, uint64_t now) { // 0 if we do not know, or that was all
    if (!roads_came || now - roads_came > 2 * (uint64_t)ROADS_EVERY || !in_washington() || (which && which >= jam_count)) return 0;
    char *p = now_on.text;
    jam = which, p[0] = 0;
    if (!which && who >= 0) copy(p, "Here's traffic! ", 40);
    copy(p + slen(p), jam_count ? jams[which].text : "No trouble reported on the highways nearby.", SAY - slen(p));
    copy(now_on.from, jam_count ? jams[which].from : "Highways", FROM);
    return on_air(TRAFFIC, now), 1;
}

static void next(uint64_t now) { // four headlines, the forecast, four headlines, the traffic
    if (kind == TRAFFIC && traffic(jam + 1, now)) return;
    if (since >= 4 || !stories) {
        since = 0, turn = !turn;
        if (turn ? forecast(now) || traffic(0, now) : traffic(0, now) || forecast(now)) return;
    }
    if (!stories) return tell(-1, now);
    since++;
    tell(story + 1, now);
}

void news_open(uint64_t now) {
    Clock c;
    plat_clock(&c);
    who = news_who(&c), story = -1, turn = 0, since = 1; // the forecast comes after three
    tell(-1, now);
    item = 0, rolling = now, blink_at = now + 2000000;
    mouth_was = SHUT, blink_was = hy_was = 0, minute_was = -1;
}

static int item_w(int i) { return gfx_text_w(F_UI, list[i].from) + 16 + gfx_text_w(F_UI, list[i].text) + 70; }

static void ticker(uint64_t now) {
    gfx_fill(0, TICK_Y, W, H - TICK_Y, 0x0a1330, 255);
    gfx_fill(0, TICK_Y, W, 4, 0xd23b46, 255);
    if (stories) {
        int x = 40 - (int)((now - rolling) * ROLL / 1000000);
        for (int i = item, k = 0; x < LOGO_X && k < stories; k++, i = (i + 1) % stories) {
            int at = x;
            x += item_w(i);
            at = gfx_text(F_UI, at, TICK_Y + 56, LEFT, list[i].from, 0xffc857, 255) + 16;
            gfx_text(F_UI, at, TICK_Y + 56, LEFT, list[i].text, 0xffffff, 255);
        }
    }
}

static void logo(void) { // a white band with the name, a red one below
    enum { RED = 0xd23b46, WIDE_ = W - LOGO_X };
    gfx_fill(LOGO_X, LOGO_Y, WIDE_, 74, 0xffffff, 255);
    gfx_fill(LOGO_X, LOGO_Y + 74, WIDE_, H - LOGO_Y - 74, RED, 255);
    gfx_text(F_BOLD, LOGO_X + WIDE_ / 2, LOGO_Y + 51, CENTER, "picoframe", RED, 255);
    gfx_round(LOGO_X + 26, LOGO_Y + 88, 58, 46, 11, 0xffffff, 255); // a frame, with a picture in it
    gfx_round(LOGO_X + 32, LOGO_Y + 94, 46, 34, 6, RED, 255);
    gfx_round(LOGO_X + 60, LOGO_Y + 99, 10, 10, 5, 0xffffff, 255);
    gfx_line(LOGO_X + 39, LOGO_Y + 122, LOGO_X + 50, LOGO_Y + 109, 5, 0xffffff, 255);
    gfx_line(LOGO_X + 50, LOGO_Y + 109, LOGO_X + 62, LOGO_Y + 122, 5, 0xffffff, 255);
    static const char *const news[4] = {"N", "E", "W", "S"};
    for (int i = 0; i < 4; i++) gfx_text(F_BOLD, LOGO_X + 122 + i * 40, LOGO_Y + 127, CENTER, news[i], 0xffffff, 255);
}

static int seen(int x, int y, int w, int h) { return x < gfx_right && x + w > gfx_left && y < gfx_bottom && y + h > gfx_top; }

static void scene(uint64_t now) {
    if (gfx_top < TICK_Y) gfx_gradient(who < 0 ? 0x050a1c : 0x0b1a45, who < 0 ? 0x10294f : 0x1b57a0);
    if (seen(0, 0, PANEL_X - 10, TICK_Y)) {
        static const short town[9][2] = {{70, 210}, {60, 270}, {74, 170}, {54, 250}, {80, 310}, {60, 200}, {70, 280}, {54, 180}, {58, 240}};
        for (int i = 0, x = 0; i < 9; x += town[i++][0]) { // the city behind the window
            gfx_fill(x, 640 - town[i][1], town[i][0] - 6, TICK_Y - 640 + town[i][1], 0x13306a, 255);
            for (int k = 0; k < town[i][1] / 44; k++) gfx_fill(x + 12 + (i * 7 + k * 5) % 3 * 14, 656 - town[i][1] + k * 40, 10, 14, 0xffd98a, 120);
        }
        if (who >= 0) news_anchor(who, FACE_X, FACE_Y, 1, mouth_was, blink_was, 0, (float)hy_was);
        else gfx_crescent(130, 130, 54, 0xf4ecc8, 255), empty_chair(FACE_X, FACE_Y);
        gfx_round(24, 590, 550, 150, 26, 0x0d2150, 255); // the desk
        gfx_round(24, 590, 550, 14, 7, 0x5fa8ff, 255);
        gfx_fill(64, 640, 470, 4, 0x5fa8ff, 90);
        gfx_fill(64, 672, 470, 4, 0x5fa8ff, 45);
    }
    if (seen(PANEL_X, 0, W - PANEL_X, PANEL_Y)) {
        Clock c;
        plat_clock(&c);
        char s[12], *p = put_num(s, (c.hour + 11) % 12 + 1, 1);
        *p++ = ':';
        put_num(p, c.min, 2);
        gfx_text(F_DATE, PANEL_X + 4, 92, LEFT, kind == FORECAST ? "The forecast" : kind == TRAFFIC ? "Traffic" : "Today's headlines", 0xffffff, 255);
        gfx_text(F_DATE, W - 44, 92, RIGHT, s, 0xffffff, 230);
    }
    if (seen(PANEL_X, PANEL_Y, PANEL_W, PANEL_H)) {
        gfx_round(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 32, 0x0a1330, 200);
        gfx_fill(TEXT_X, PANEL_Y + 40, 7, 38, 0xd23b46, 255);
        gfx_text(F_UI, TEXT_X + 24, PANEL_Y + 71, LEFT, now_on.from, 0xffc857, 255);
        lines(words_font, said, 0);
        if (kind == FORECAST) weather_days(PANEL_X + 20, PANEL_Y + 320, PANEL_W - 40);
        if (kind == TRAFFIC) {
            gfx_round(PANEL_X + PANEL_W - 170, PANEL_Y + 34, 134, 50, 25, 0x1c2747, 255);
            for (int i = 0; i < 3; i++) { // red for an incident, amber for works, green for nothing
                static const uint32_t lamp[3] = {0xff4a4a, 0xffc040, 0x3ddc97};
                gfx_round(PANEL_X + PANEL_W - 156 + i * 38, PANEL_Y + 44, 30, 30, 15, lamp[i], i == (!jam_count ? 2 : jams[jam < jam_count ? jam : 0].rank >= 1000) ? 255 : 50);
            }
        }
    }
    if (gfx_bottom > TICK_Y) ticker(now);
    if (seen(LOGO_X, LOGO_Y, W - LOGO_X, H - LOGO_Y)) logo();
}

int news_draw(uint64_t now, int force) {
    static int px;
    poll(now);
    if (news_come) {
        news_come = 0, item = 0, rolling = now;
        if (kind == HELLO) tell(-1, now); // it may have said that they are not here yet
        redraw(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
    }
    Clock c;
    plat_clock(&c);
    if (now > ends && news_who(&c) != who) who = news_who(&c), mouth_was = SHUT, blink_was = hy_was = 0, tell(-1, now), redraw_all(); // the next shift
    if (now > ends + 3000000) {
        int was = kind;
        next(now);
        redraw(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
        if (kind != was) redraw(PANEL_X, 40, W - PANEL_X, 80);
    }
    int at = now < ends ? (int)((now - began) * LETTERS / 1000000) : slen(now_on.text), len = slen(now_on.text), line = 0, line0 = 0;
    if (at > len) at = len;
    int word = at;
    while (word > 0 && (word == len || now_on.text[word - 1] != ' ')) word--;
    if (word != said) { // the line with the new word, or more if we were slow
        int l = gfx_left, t = gfx_top, r = gfx_right, b = gfx_bottom;
        gfx_clip(0, 0, 0, 0), lines(words_font, said, &line0), lines(words_font, said = word, &line), gfx_clip(l, t, r, b);
        redraw(PANEL_X, PANEL_Y + 152 + line0 * line_h - 46, PANEL_W, 64 + (line - line0) * line_h);
    }
    if (now >= head_at) {
        head_at = now + 80000;
        int mouth = who >= 0 && at < len ? shape(now_on.text[at]) : SHUT, blink = who >= 0 && now >= blink_at, hy = who >= 0 && at < len && word / 5 % 2 ? 4 : 0;
        if (now >= blink_at + 130000) blink_at = now + 1800000 + (uint64_t)(slen(now_on.text) * 37 % 23) * 100000;
        hy = hy_was + (hy > hy_was) - (hy < hy_was);
        if (mouth != mouth_was || blink != blink_was || hy != hy_was) {
            mouth_was = mouth, blink_was = blink, hy_was = hy;
            redraw(FACE_X - 152, FACE_Y - 156, 304, 350);
        }
    }
    if (c.min != minute_was) minute_was = c.min, redraw(PANEL_X, 40, W - PANEL_X, 80);
    if (stories) while ((int)((now - rolling) * ROLL / 1000000) > item_w(item)) rolling += (uint64_t)item_w(item) * 1000000 / ROLL, item = (item + 1) % stories;
    int moved = (int)((now - rolling) * ROLL / 1000000) + item * 100000;
    if (!redraw_next(force)) {
        if (!stories || moved == px) return 0;
        gfx_clip(0, TICK_Y + 4, LOGO_X, H);
    }
    if (gfx_bottom > TICK_Y) px = moved;
    scene(now);
    return 1;
}

// ---- for the show --------------------------------------------------------

void news_fetch(uint64_t now) { poll(now); }
int news_quiet(void) { return !request; }
const Story *news_stories(int *count) { return *count = stories, list; }
const Jam *news_jams(int *count) { return *count = roads_came && in_washington() ? jam_count : -1, jams; }
const char *news_name(int who) { return cast[who].name; }
int news_shape(char c) { return shape(c); }
int news_thousandths(const char *v) { return thousandths(v); }
int news_roll(uint64_t now) {
    if (news_come || !rolling) news_come = item = 0, rolling = now;
    if (stories) while ((int)((now - rolling) * ROLL / 1000000) > item_w(item)) rolling += (uint64_t)item_w(item) * 1000000 / ROLL, item = (item + 1) % stories;
    return stories ? (int)((now - rolling) * ROLL / 1000000) + item * 100000 : 0;
}
void news_ticker(uint64_t now) { ticker(now); }
void news_logo(void) { logo(); }
void news_chair(float cx, float cy) { empty_chair(cx, cy); }
