// Today's headlines, read by a news anchor who moves the mouth to the letters. The headlines are from four
// feeds, fetched only while this shows. A small part of the picture changes at a time: the head, a line, the ticker.
#include "app.h"
#include "gfx.h"
#include "http.h"
#include "plat.h"

enum { FEEDS = 4, EACH = 10, TEXT = 150, FROM = 30 };
static const struct { const char *name, *url; } feeds[FEEDS] = {
    {"Google News", "https://news.google.com/rss?hl=en-US&gl=US&ceid=US:en"}, {"BBC News", "https://feeds.bbci.co.uk/news/rss.xml"},
    {"NPR", "https://feeds.npr.org/1001/rss.xml"}, {"Hacker News", "https://news.ycombinator.com/rss"}};
typedef struct { char text[TEXT], from[FROM]; } Story;
static Story list[FEEDS * EACH], fresh[FEEDS][EACH];
static int stories, got[FEEDS];
static int request, feed, news_come; // feed: the one being fetched
static uint64_t next_at, asked_at;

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

static void poll(uint64_t now) {
    int joined;
    if (request) {
        int s = http_state(request);
        // One that does not answer takes 20 s to give up. Until then, what there is.
        if (!stories && feed && now > asked_at + 4000000) {
            for (int f = 0; f < feed; f++) if (got[f]) { mix(); break; }
        }
        if (s == HTTP_BUSY) return;
        request = 0;
        int n = s == HTTP_DONE && http_status == 200 ? read_feed(http_body, http_size, feed) : 0;
        if (n) got[feed] = n; // otherwise the old ones stay
        else {
            static char b[160];
            copy(b, "news: nothing from ", sizeof b), copy(b + slen(b), feeds[feed].name, 40);
            copy(b + slen(b), s == HTTP_FAILED ? ": " : ": status ", 20);
            if (s == HTTP_FAILED) copy(b + slen(b), http_why, 60);
            else put_num(b + slen(b), (unsigned)http_status, 1);
            plat_log(b);
        }
        if (++feed < FEEDS) return;
        feed = 0;
        int all = 0;
        for (int f = 0; f < FEEDS; f++) all += got[f];
        next_at = now + (n || all ? 1200000000 : 30000000);
        if (all) mix(), plat_log("news: the headlines are here");
        return;
    }
    if (now < next_at || !http_idle()) return;
    plat_network(&joined);
    if (!joined || !plat_utc()) {
        next_at = now + 1000000;
        return;
    }
    web_lost();
    if (!feed) asked_at = now;
    request = http_get(feeds[feed].url);
}

// ---- the anchor ----------------------------------------------------------

enum { SHUT, SMALL, WIDE, ROUND, OPEN };

static int shape(char c) { // of the mouth
    c |= 32;
    if (c == 'a' || c == 'i') return OPEN;
    if (c == 'e' || c == 's' || c == 'z' || c == 'y') return WIDE;
    if (c == 'o' || c == 'u' || c == 'w' || c == 'q') return ROUND;
    if (c == 'm' || c == 'b' || c == 'p' || c < 'a' || c > 'z') return SHUT;
    return SMALL;
}

// cx, cy: the middle of the face. s: its size, 1 is 215 high. hx, hy: how far the head has moved.
void news_anchor(float cx, float cy, float s, int mouth, int blink, float hx, float hy) {
    enum { SKIN = 0xe3b088, SHADE = 0xc48e68, HAIR = 0x3b2620, SUIT = 0x22345c, LAPEL = 0x2f4576 };
#define R(x, y, w, h, r, c) gfx_round((int)(cx + (x) * s), (int)(cy + (y) * s), (int)((w) * s + .5f), (int)((h) * s + .5f), (int)((r) * s), c, 255)
#define L(x0, y0, x1, y1, w, c) gfx_line(cx + (x0) * s, cy + (y0) * s, cx + (x1) * s, cy + (y1) * s, (w) * s, c, 255)
    R(-190, 160, 380, 320, 84, SUIT);
    L(0, 158, 0, 262, 74, 0xffffff);
    R(-14, 156, 28, 30, 9, 0xd23b46);
    L(0, 190, 0, 300, 24, 0xd23b46);
    L(-62, 150, -22, 300, 44, LAPEL), L(62, 150, 22, 300, 44, LAPEL);
    R(-36, 80, 72, 88, 26, SHADE);
    cx += hx, cy += hy;
    R(-99, -126, 198, 170, 84, HAIR);
    R(-104, -20, 30, 52, 15, SHADE), R(74, -20, 30, 52, 15, SHADE);
    R(-88, -100, 176, 212, 82, SKIN);
    R(-92, -124, 184, 62, 31, HAIR);
    L(-76, -76, -20, -84, 34, HAIR), L(76, -80, 80, -58, 22, HAIR);
    for (int k = -1; k < 2; k += 2) {
        L(k * 55, -36 - (mouth == OPEN) * 4, k * 24, -37 - (mouth == OPEN) * 4, 8, HAIR);
        if (blink) L(k * 52, -8, k * 26, -8, 5, SHADE);
        else {
            R(k * 39 - 17, -21, 34, 26, 13, 0xffffff);
            R(k * 39 - 9, -17, 18, 18, 9, 0x33281f);
            R(k * 39 - 1, -14, 6, 6, 3, 0xffffff);
        }
    }
    L(0, 0, -7, 26, 6, SHADE), L(-7, 26, 5, 28, 6, SHADE);
    if (mouth == SHUT) L(-24, 58, 0, 63, 6, 0xa84a4a), L(0, 63, 24, 58, 6, 0xa84a4a);
    else {
        static const signed char size[5][2] = {{0, 0}, {34, 12}, {56, 18}, {28, 28}, {46, 34}};
        int w = size[mouth][0], h = size[mouth][1];
        R(-w / 2 - 4, 62 - h / 2 - 4, w + 8, h + 8, h / 2 + 4, 0xb85a55);
        R(-w / 2, 62 - h / 2, w, h, h / 2, 0x5a1822);
        if (mouth == WIDE || mouth == OPEN) R(-w / 2 + 7, 62 - h / 2, w - 14, 7, 3, 0xffffff);
    }
#undef R
#undef L
}

// ---- the show ------------------------------------------------------------

enum { FACE_X = 310, FACE_Y = 300, PANEL_X = 590, PANEL_Y = 130, PANEL_W = 650, PANEL_H = 480, TEXT_X = PANEL_X + 36, TICK_Y = 716, TICK_X = 236 };
enum { LETTERS = 15, ROLL = 110 }; // a second, and pixels a second
static Story now_on;
static int story, said, words_font, line_h, mouth_was, blink_was, hy_was, minute_was;
static int item;
static uint64_t began, ends, head_at, rolling, blink_at;


// Draws the words that have begun. Returns how many lines the whole of it takes.
static int lines(int font, int draw_to, int *line_of) {
    int x = TEXT_X, line = 0, i = 0;
    while (now_on.text[i]) {
        char word[TEXT];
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

static void tell(int which, uint64_t now) { // -1: the greeting
    static const char *const hello[3] = {"Good morning.", "Good afternoon.", "Good evening."};
    Clock c;
    plat_clock(&c);
    if (which < 0 || !stories) {
        char *p = now_on.text;
        copy(p, hello[c.hour >= 4 && c.hour < 12 ? 0 : c.hour >= 12 && c.hour < 18 ? 1 : 2], 40);
        copy(p + slen(p), stories ? " Here are today's headlines." : " One moment please, the headlines are on their way.", 80);
        copy(now_on.from, "picoframe news", FROM);
        which = -1;
    } else now_on = list[which % stories], which %= stories;
    story = which, began = now, said = -1;
    ends = now + (uint64_t)slen(now_on.text) * 1000000 / LETTERS;
    gfx_clip(0, 0, 0, 0); // only measuring
    words_font = F_DATE, line_h = 62;
    if (lines(F_DATE, -1, 0) > 5) words_font = F_UI, line_h = 46;
    gfx_clip(0, 0, W, H);
}

void news_open(uint64_t now) {
    tell(-1, now);
    item = 0, rolling = now, blink_at = now + 2000000;
    mouth_was = SHUT, blink_was = hy_was = 0, minute_was = -1;
}

static int item_w(int i) { return gfx_text_w(F_UI, list[i].from) + 16 + gfx_text_w(F_UI, list[i].text) + 70; }

static void ticker(uint64_t now) {
    gfx_fill(0, TICK_Y, W, H - TICK_Y, 0x0a1330, 255);
    gfx_fill(0, TICK_Y, W, 4, 0xd23b46, 255);
    if (stories) {
        int x = TICK_X + 20 - (int)((now - rolling) * ROLL / 1000000);
        for (int i = item, k = 0; x < W && k < stories; k++, i = (i + 1) % stories) {
            int at = x;
            x += item_w(i);
            at = gfx_text(F_UI, at, TICK_Y + 56, LEFT, list[i].from, 0xffc857, 255) + 16;
            gfx_text(F_UI, at, TICK_Y + 56, LEFT, list[i].text, 0xffffff, 255);
        }
    }
    gfx_fill(0, TICK_Y, TICK_X, H - TICK_Y, 0xd23b46, 255);
    gfx_text(F_UI, TICK_X / 2, TICK_Y + 54, CENTER, "HEADLINES", 0xffffff, 255);
}

static int seen(int x, int y, int w, int h) { return x < gfx_right && x + w > gfx_left && y < gfx_bottom && y + h > gfx_top; }

static void scene(uint64_t now) {
    if (gfx_top < TICK_Y) gfx_gradient(0x0b1a45, 0x1b57a0);
    if (seen(0, 0, PANEL_X - 10, TICK_Y)) {
        static const short town[9][2] = {{70, 210}, {60, 270}, {74, 170}, {54, 250}, {80, 310}, {60, 200}, {70, 280}, {54, 180}, {58, 240}};
        for (int i = 0, x = 0; i < 9; x += town[i++][0]) { // the city behind the window
            gfx_fill(x, 640 - town[i][1], town[i][0] - 6, TICK_Y - 640 + town[i][1], 0x13306a, 255);
            for (int k = 0; k < town[i][1] / 44; k++) gfx_fill(x + 12 + (i * 7 + k * 5) % 3 * 14, 656 - town[i][1] + k * 40, 10, 14, 0xffd98a, 120);
        }
        news_anchor(FACE_X, FACE_Y, 1, mouth_was, blink_was, 0, (float)hy_was);
        gfx_round(24, 590, 550, 150, 26, 0x0d2150, 255); // the desk
        gfx_round(24, 590, 550, 14, 7, 0x5fa8ff, 255);
        gfx_text(F_DATE, 299, 672, CENTER, "picoframe news", 0xffffff, 255);
    }
    if (seen(PANEL_X, 0, W - PANEL_X, PANEL_Y)) {
        Clock c;
        plat_clock(&c);
        char s[12], *p = put_num(s, (c.hour + 11) % 12 + 1, 1);
        *p++ = ':';
        put_num(p, c.min, 2);
        gfx_text(F_DATE, PANEL_X + 4, 92, LEFT, "Today's headlines", 0xffffff, 255);
        gfx_text(F_DATE, W - 44, 92, RIGHT, s, 0xffffff, 230);
    }
    if (seen(PANEL_X, PANEL_Y, PANEL_W, PANEL_H)) {
        gfx_round(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 32, 0x0a1330, 200);
        gfx_round(TEXT_X, PANEL_Y + 34, gfx_text_w(F_UI, now_on.from) + 44, 50, 25, 0xd23b46, 255);
        gfx_text(F_UI, TEXT_X + 22, PANEL_Y + 70, LEFT, now_on.from, 0xffffff, 255);
        lines(words_font, said, 0);
    }
    if (gfx_bottom > TICK_Y) ticker(now);
}

int news_draw(uint64_t now, int force) {
    static int px;
    poll(now);
    if (news_come) {
        news_come = 0, item = 0, rolling = now;
        if (story < 0) tell(-1, now); // it may have said that they are not here yet
        redraw(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
    }
    if (now > ends + 3000000) {
        tell(story + 1, now);
        redraw(PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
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
        int mouth = at < len ? shape(now_on.text[at]) : SHUT, blink = now >= blink_at, hy = at < len && word / 5 % 2 ? 4 : 0;
        if (now >= blink_at + 130000) blink_at = now + 1800000 + (uint64_t)(slen(now_on.text) * 37 % 23) * 100000;
        hy = hy_was + (hy > hy_was) - (hy < hy_was);
        if (mouth != mouth_was || blink != blink_was || hy != hy_was) {
            mouth_was = mouth, blink_was = blink, hy_was = hy;
            redraw(FACE_X - 108, FACE_Y - 130, 216, 250);
        }
    }
    Clock c;
    plat_clock(&c);
    if (c.min != minute_was) minute_was = c.min, redraw(PANEL_X, 40, W - PANEL_X, 80);
    if (stories) while ((int)((now - rolling) * ROLL / 1000000) > item_w(item)) rolling += (uint64_t)item_w(item) * 1000000 / ROLL, item = (item + 1) % stories;
    int moved = (int)((now - rolling) * ROLL / 1000000) + item * 100000;
    if (!redraw_next(force)) {
        if (!stories || moved == px) return 0;
        gfx_clip(TICK_X, TICK_Y + 4, W, H);
    }
    if (gfx_bottom > TICK_Y) px = moved;
    scene(now);
    return 1;
}
