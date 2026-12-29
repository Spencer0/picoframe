// A small web browser: text and links, no pictures, no scripts. The page is laid out while it still
// comes in. Made with Hacker News in mind.
#include "app.h"
#include "gfx.h"
#include "http.h"
#include "plat.h"

enum { BAR = 116, LEFT_X = 48, RIGHT_X = W - 48, RUNS = 60000, TEXT = 3 << 20, LINKS = 12000, DEEP = 128, KEPT = 4, KEPT_SIZE = 1 << 20, PAST = 32 };
enum { BACK_X = 130, ADDR_X = 236, GO_X = 1156 };

// ---- the page, laid out ---------------------------------------------------

typedef struct { int y, text; short x, w; uint8_t font, look; uint16_t link; } Run; // y: of the baseline
enum { PLAIN, DIM, HEAD, TYPED };
typedef struct { uint8_t font, look, pre, hidden; uint16_t link; short indent; } Style;
typedef struct { char tag[12]; Style s; } Open;

static Run runs[RUNS];
static char text[TEXT], title[120];
static int links[LINKS]; // where in text each address is
static int text_end; // where the last run's text ends
static int nruns, ntext, nlinks, page_h;
static Open stack[DEEP];
static int deep;
static Style now_s;
static int pen_x, pen_y, line_first, space, gap, row_indent, list_n[8], lists, in_title, in_main, seen_main;

static const char *src;
static int src_n, src_at, src_done; // done: no more will come
static int plain;                   // not HTML: as it is

static int slen(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}
static int low(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int is(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}
static int begins(const char *s, const char *with) {
    while (*with) if (*s++ != *with++) return 0;
    return 1;
}
static const char *find(const char *s, const char *what) {
    for (; *s; s++) if (begins(s, what)) return s;
    return 0;
}
static void copy(char *to, const char *s, int size) {
    int i = 0;
    for (; s[i] && i < size - 1; i++) to[i] = s[i];
    to[i] = 0;
}

static int tall(int font) { return font == F_UI ? 46 : font == F_MONO ? 34 : font == F_DATE ? 70 : 38; }
static int left_edge(void) { return LEFT_X + now_s.indent + row_indent; }

static void end_line(void) {
    if (nruns > line_first) {
        int h = 0;
        for (int i = line_first; i < nruns; i++) if (tall(runs[i].font) > h) h = tall(runs[i].font);
        for (int i = line_first; i < nruns; i++) runs[i].y = pen_y + h * 3 / 4;
        pen_y += h;
        gap = 0;
    }
    line_first = nruns, pen_x = left_edge(), space = 0;
    page_h = pen_y;
}

static void block(int want) { // on a new line, with at least this much room above
    end_line();
    if (want > gap) pen_y += want - gap, gap = want;
}

static void put_word(const char *w, int n) {
    static char b[400];
    if (n > 399) n = 399;
    __builtin_memcpy(b, w, (unsigned)n), b[n] = 0;
    int wide = gfx_text_w(now_s.font, b), blank = space && pen_x > left_edge() ? gfx_text_w(now_s.font, " ") : 0;
    if (pen_x + blank + wide > RIGHT_X) {
        if (wide > RIGHT_X - left_edge() && n > 1) { // too long for any line: in pieces
            put_word(w, n / 2), space = 0;
            return put_word(w + n / 2, n - n / 2);
        }
        end_line();
        blank = 0;
    }
    if (nruns == RUNS || ntext + n + 3 > TEXT) return;
    Run *r = nruns > line_first ? &runs[nruns - 1] : 0;
    if (r && r->font == now_s.font && r->look == now_s.look && r->link == now_s.link && r->x + r->w == pen_x && text_end == ntext) ntext--; // goes on
    else {
        r = &runs[nruns++];
        *r = (Run){pen_y, ntext, (short)(pen_x + blank), 0, now_s.font, now_s.look, now_s.link};
        pen_x += blank, blank = 0;
    }
    if (blank) text[ntext++] = ' ';
    __builtin_memcpy(text + ntext, b, (unsigned)n);
    ntext += n, text[ntext++] = 0, text_end = ntext;
    pen_x += blank + wide, r->w = (short)(pen_x - r->x);
    space = 0;
}

// ---- characters ----------------------------------------------------------
// The fonts know ASCII, so everything else becomes the nearest thing in it.

static const char *ascii_for(uint32_t c) {
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    static char one[2];
    if (c < 128) return one[0] = (char)c, one;
    if (c >= 0xc0 && c < 0x100) return one[0] = latin[c - 0xc0], one;
    if (c >= 0x100 && c < 0x180) return one[0] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs"[c - 0x100], one;
    switch (c) {
    case 0xa0: case 0x2002: case 0x2003: case 0x2009: case 0x202f: return " ";
    case 0xad: case 0x200b: case 0x200c: case 0x200d: case 0x200e: case 0x200f: case 0x2060: case 0xfeff: case 0xfe0f: return "";
    case 0x2018: case 0x2019: case 0x201a: case 0x2032: case 0xb4: case 0x2bc: return "'";
    case 0x201c: case 0x201d: case 0x201e: case 0x2033: case 0xab: case 0xbb: return "\"";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2212: case 0x2015: return "-";
    case 0x2014: return "--";
    case 0x2026: return "...";
    case 0x2022: case 0xb7: case 0x25cf: case 0x2219: return "*";
    case 0xa9: return "(c)";
    case 0xae: return "(R)";
    case 0x2122: return "(TM)";
    case 0xb0: return "deg";
    case 0xb1: return "+/-";
    case 0xd7: return "x";
    case 0xa3: return "GBP ";
    case 0x20ac: return "EUR ";
    case 0xbd: return "1/2";
    case 0xb2: return "^2";
    case 0xb3: return "^3";
    case 0xb5: case 0x3bc: return "u";
    case 0x2190: return "<-";
    case 0x2192: return "->";
    case 0x2191: case 0x25b2: return "^";
    case 0x2193: return "v";
    case 0x2264: return "<=";
    case 0x2265: return ">=";
    case 0x2260: return "!=";
    case 0x2248: return "~";
    default: return c >= 0x1f000 || (c >= 0x2600 && c < 0x2800) ? "" : "?";
    }
}

static int read_char(const char *s, int n, uint32_t *c) { // UTF-8 or an &entity; how many bytes it took
    const uint8_t *p = (const uint8_t *)s;
    if (*p == '&') {
        static const struct { char name[8]; uint32_t c; } known[] = {
            {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", 0xa0}, {"mdash", 0x2014}, {"ndash", 0x2013},
            {"hellip", 0x2026}, {"rsquo", 0x2019}, {"lsquo", 0x2018}, {"rdquo", 0x201d}, {"ldquo", 0x201c}, {"copy", 0xa9}, {"middot", 0xb7},
            {"bull", 0x2022}, {"raquo", 0xbb}, {"laquo", 0xab}, {"times", 0xd7}, {"rarr", 0x2192}, {"larr", 0x2190}, {"reg", 0xae},
            {"trade", 0x2122}, {"deg", 0xb0}, {"eacute", 0xe9}, {"zwnj", 0x200c}, {"shy", 0xad}, {"thinsp", 0x2009}, {"minus", 0x2212}};
        char name[10];
        int k = 0;
        while (k < 9 && k + 1 < n && s[k + 1] != ';' && s[k + 1] > ' ' && s[k + 1] != '&' && s[k + 1] != '<') name[k] = s[k + 1], k++;
        name[k] = 0;
        int end = k + 1 + (k + 1 < n && s[k + 1] == ';');
        if (name[0] == '#') {
            uint32_t v = 0;
            int hex = low(name[1]) == 'x';
            for (const char *d = name + 1 + hex; *d; d++) {
                int x = *d >= '0' && *d <= '9' ? *d - '0' : hex && low(*d) >= 'a' && low(*d) <= 'f' ? low(*d) - 'a' + 10 : 0;
                v = v * (hex ? 16 : 10) + (uint32_t)x;
            }
            if (k > 1) return *c = v ? v : '?', end;
        }
        for (unsigned i = 0; i < sizeof known / sizeof *known; i++) if (is(known[i].name, name)) return *c = known[i].c, end;
        return *c = '&', 1;
    }
    if (*p < 0x80) return *c = *p, 1;
    int more = *p >= 0xf0 ? 3 : *p >= 0xe0 ? 2 : *p >= 0xc0 ? 1 : 0;
    if (!more || more >= n) return *c = '?', 1;
    uint32_t v = *p & (0x3fu >> more);
    for (int i = 1; i <= more; i++) {
        if ((p[i] & 0xc0) != 0x80) return *c = '?', 1;
        v = v << 6 | (p[i] & 0x3f);
    }
    return *c = v, more + 1;
}

static void put_text(const char *s, int n) {
    char word[200];
    int k = 0;
    if (in_title) {
        int t = slen(title);
        while (n > 0) {
            uint32_t c;
            int used = read_char(s, n, &c);
            s += used, n -= used;
            for (const char *a = ascii_for(c); *a && t < (int)sizeof title - 1; a++) if (*a > ' ' || (t && title[t - 1] != ' ')) title[t++] = *a > ' ' ? *a : ' ';
        }
        title[t] = 0;
        return;
    }
    if (now_s.hidden) return;
    while (n > 0) {
        uint32_t c;
        int used = read_char(s, n, &c);
        s += used, n -= used;
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ') {
            if (k) put_word(word, k), k = 0;
            if (!now_s.pre) space = 1;
            else if (c == '\n') {
                if (nruns == line_first) pen_y += tall(now_s.font);
                end_line();
            } else if (c != '\r') pen_x += gfx_text_w(now_s.font, " ") * (c == '\t' ? 4 : 1);
            continue;
        }
        for (const char *a = ascii_for(c); *a; a++) {
            if (*a == ' ' || k == 199) { put_word(word, k), k = 0; if (*a == ' ') { space = 1; continue; } }
            word[k++] = *a;
        }
    }
    if (k) put_word(word, k);
}

// ---- tags ----------------------------------------------------------------

static int attribute(const char *s, int n, const char *name, char *out, int size) { // 1 if the tag has it
    int k = slen(name);
    out[0] = 0;
    for (int i = 0; i < n;) {
        while (i < n && s[i] <= ' ') i++;
        int at = i;
        while (i < n && s[i] != '=' && s[i] > ' ') i++;
        int len = i - at, ours = len == k;
        for (int j = 0; ours && j < k; j++) ours = low(s[at + j]) == name[j];
        while (i < n && s[i] <= ' ') i++;
        if (i >= n || s[i] != '=') {
            if (ours) return 1;
            if (i == at) i++;
            continue;
        }
        for (i++; i < n && s[i] <= ' ';) i++;
        char q = i < n && (s[i] == '"' || s[i] == '\'') ? s[i++] : 0;
        int o = 0;
        while (i < n && (q ? s[i] != q : s[i] > ' ')) {
            uint32_t c;
            int used = read_char(s + i, n - i, &c);
            if (ours && c != '&' && s[i] != '&') c = (uint8_t)s[i], used = 1; // addresses stay as they are
            if (ours && c < 256 && o < size - 1) out[o++] = (char)c;
            i += used;
        }
        if (ours) return out[o] = 0, 1;
        i += q != 0;
    }
    return 0;
}

static int one_of(const char *tag, const char *list) { // list: " a b c "
    int n = slen(tag);
    for (const char *s = list; *s; s++) if (*s == ' ' && begins(s + 1, tag) && s[1 + n] == ' ') return 1;
    return 0;
}

static void close_tag(const char *tag) {
    int i = deep - 1;
    while (i >= 0 && !is(stack[i].tag, tag)) i--;
    if (i < 0) return;
    if (now_s.hidden) {} // leaves no trace
    else if (one_of(tag, " p h1 h2 h3 h4 h5 h6 ul ol blockquote pre table dl figure ")) block(18);
    else if (one_of(tag, " div li tr section article main header figcaption dd dt form center title ")) end_line();
    if (one_of(tag, " ul ol ") && lists) lists--;
    if (is(tag, "body")) now_s.hidden = 0;
    if (is(tag, "title")) in_title = 0;
    if (is(tag, "main") && in_main) in_main = 0, src_done |= 2; // the rest is the way out
    deep = i, now_s = stack[i].s;
    if (pen_x < left_edge()) pen_x = left_edge();
}

static void clear_page(void) {
    nruns = ntext = nlinks = text_end = line_first = space = row_indent = 0;
    page_h = pen_y = gap = 20;
    pen_x = left_edge();
}

static int scroll, touched_page;

static void open_tag(const char *tag, const char *s, int n) {
    static char v[600];
    if (is(tag, "br")) {
        if (nruns == line_first) pen_y += now_s.hidden ? 0 : 16;
        end_line();
        return;
    }
    if (is(tag, "hr")) { block(24); return; }
    if (is(tag, "img")) {
        if (!now_s.hidden && attribute(s, n, "alt", v, 100) && slen(v) > 2) {
            Style was = now_s;
            now_s.look = DIM, space = 1;
            put_text("[", 1), put_text(v, slen(v)), put_text("]", 1);
            now_s = was, space = 1;
        }
        return;
    }
    if (one_of(tag, " meta link input wbr source area base col embed track param ") || (n && s[n - 1] == '/' && one_of(tag, " path use rect circle "))) return;
    if (one_of(tag, " p li tr td th dd dt option ") && deep && is(stack[deep - 1].tag, tag)) close_tag(tag);
    if (deep == DEEP) return;
    copy(stack[deep].tag, tag, 12), stack[deep++].s = now_s;

    if (one_of(tag, " script style svg noscript template nav footer button select textarea iframe video audio canvas dialog object math ")) now_s.hidden = 1;
    if (is(tag, "head")) now_s.hidden = 1;
    if (attribute(s, n, "class", v, sizeof v) && (one_of(v, " votelinks hnname navs reply mw-editsection mw-jump-link nomob ") || begins(v, "togg") ||
        begins(v, "sr-only") || begins(v, "visually-hidden") || find(v, "navbox") || find(v, "vector-header") || find(v, "vector-dropdown") || find(v, "mw-portlet"))) now_s.hidden = 1;
    if (is(tag, "body")) now_s.hidden = 0;
    if (is(tag, "title")) in_title = !title[0]; // drawings have titles too
    if (attribute(s, n, "hidden", v, 10) || (attribute(s, n, "aria-hidden", v, 10) && is(v, "true")) ||
        (attribute(s, n, "style", v, 200) && (find(v, "display:none") || find(v, "display: none")))) now_s.hidden = 1;
    if (is(tag, "main") && !seen_main && !now_s.hidden) { // what came before was only the way in
        if (!touched_page) clear_page();
        seen_main = in_main = 1;
    }
    if (is(tag, "a") && attribute(s, n, "href", v, sizeof v) && v[0] && v[0] != '#' && nlinks < LINKS - 1 && ntext + slen(v) + 1 < TEXT) {
        links[++nlinks] = ntext;
        copy(text + ntext, v, sizeof v);
        ntext += slen(v) + 1;
        now_s.link = (uint16_t)nlinks;
    }
    if (now_s.hidden) return;
    if (tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' && !tag[2]) block(tag[1] < '4' ? 34 : 24), now_s.font = tag[1] == '1' ? F_DATE : tag[1] < '5' ? F_UI : F_SMALL, now_s.look = HEAD;
    else if (one_of(tag, " p ul ol table dl figure ")) block(18);
    else if (is(tag, "blockquote")) block(18), now_s.indent += 40, now_s.look = DIM;
    else if (is(tag, "pre")) block(18), now_s.pre = 1, now_s.font = F_MONO, now_s.look = TYPED;
    else if (one_of(tag, " code kbd samp tt ")) now_s.font = now_s.font == F_SMALL ? F_MONO : now_s.font, now_s.look = TYPED;
    else if (one_of(tag, " small sup sub figcaption cite time ")) now_s.look = now_s.look == PLAIN ? DIM : now_s.look;
    else if (one_of(tag, " b strong ")) now_s.look = now_s.look == PLAIN || now_s.look == DIM ? HEAD : now_s.look;
    else if (one_of(tag, " td th ")) space = 1;
    if (one_of(tag, " div li tr section article main header figcaption dd dt form center address ")) end_line();
    if (is(tag, "tr")) row_indent = 0;
    if (one_of(tag, " ul ol ")) {
        if (lists < 8) list_n[lists] = is(tag, "ol") ? 1 : 0;
        lists++, now_s.indent += 36;
    }
    if (is(tag, "dd")) now_s.indent += 36;
    if (is(tag, "li") && !now_s.hidden) {
        char mark[14] = "*";
        if (lists && lists <= 8 && list_n[lists - 1]) put_num(mark, (unsigned)list_n[lists - 1]++, 1), copy(mark + slen(mark), ".", 2);
        pen_x = left_edge() - gfx_text_w(now_s.font, mark) - 10;
        int link = now_s.link;
        now_s.link = 0;
        put_word(mark, slen(mark));
        now_s.link = (uint16_t)link, pen_x = left_edge();
    }
    if (attribute(s, n, "class", v, sizeof v)) { // Hacker News
        if (begins(v, "athing")) block(is(v, "athing comtr") ? 26 : 16);
        if (is(v, "titleline")) now_s.font = F_UI, now_s.look = HEAD;
        if (begins(v, "sitebit") || is(v, "subtext") || is(v, "comhead") || is(v, "rank")) now_s.font = F_SMALL, now_s.look = DIM;
        if (is(v, "ind") && attribute(s, n, "indent", v, 8)) {
            int k = 0;
            for (const char *d = v; *d >= '0' && *d <= '9'; d++) k = k * 10 + *d - '0';
            row_indent = (k > 12 ? 12 : k) * 44, pen_x = left_edge();
        }
    }
}

static void begin_page(const char *s, int n, int done, int as_is) {
    src = s, src_n = n, src_at = 0, src_done = done, plain = as_is;
    now_s = (Style){.font = as_is ? F_MONO : F_SMALL, .pre = (uint8_t)as_is};
    deep = lists = in_title = in_main = seen_main = 0;
    title[0] = 0;
    clear_page();
}

static int laid_out(void) { return src_done & 2 || (src_done && src_at >= src_n); }

static int lay_out(int budget) { // 1 if it got further
    int from = src_at, end = src_at + budget < src_n ? src_at + budget : src_n;
    if (src_done & 2) return 0;
    while (src_at < end && !(src_done & 2)) {
        const char *s = src + src_at;
        int n = src_n - src_at, k = 1;
        if (plain) {
            for (k = 0; k < n && s[k] != '\n';) k++;
            if (k == n && !src_done) break;
            k += k < n;
            put_text(s, k), src_at += k;
            continue;
        }
        if (*s != '<' || (n > 1 && !(low(s[1]) >= 'a' && low(s[1]) <= 'z') && s[1] != '/' && s[1] != '!' && s[1] != '?')) {
            while (k < n && s[k] != '<') k++;
            if (k == n && !src_done) { // up to the last whole word
                while (k && (uint8_t)s[k - 1] > ' ') k--;
                if (!k) break;
            }
            put_text(s, k), src_at += k;
            continue;
        }
        if (n > 3 && s[1] == '!' && s[2] == '-' && s[3] == '-') { // a remark
            for (k = 4; k + 2 < n && !(s[k] == '-' && s[k + 1] == '-' && s[k + 2] == '>');) k++;
            if (k + 2 >= n && !src_done) break;
            src_at += k + 3 < n ? k + 3 : n;
            continue;
        }
        char q = 0, tag[12];
        while (k < n && (q || s[k] != '>')) { // its end, not counting any inside quotes
            if (q ? s[k] == q : (s[k] == '"' || s[k] == '\'') && s[k - 1] == '=') q = q ? 0 : s[k];
            k++;
        }
        if (k == n) {
            if (!src_done) break;
            src_at = src_n;
            break;
        }
        int closing = s[1] == '/', at = 1 + closing, t = 0;
        while (at < k && s[at] > ' ' && s[at] != '/' && t < 11) tag[t++] = (char)low(s[at++]);
        tag[t] = 0;
        int next = src_at + k + 1;
        if (!closing && one_of(tag, " script style textarea ")) { // what is inside is not HTML
            const char *p = src + next;
            int left = src_n - next, j = 0;
            for (; j + 2 + t <= left; j++) if (p[j] == '<' && p[j + 1] == '/') {
                int i = 0;
                while (i < t && low(p[j + 2 + i]) == tag[i]) i++;
                if (i == t) break;
            }
            if (j + 2 + t > left) {
                if (!src_done) break;
                j = left;
            }
            src_at = next + j;
            continue;
        }
        src_at = next;
        if (closing) close_tag(tag);
        else if (t && s[1] != '!' && s[1] != '?') open_tag(tag, s + at, k - at);
        if (src_at < next) break;
    }
    if (laid_out()) end_line();
    page_h = pen_y + (nruns > line_first ? 50 : 0);
    for (int i = line_first; i < nruns; i++) runs[i].y = pen_y + 34; // the line still being filled
    return src_at > from;
}

// ---- going places --------------------------------------------------------

static const struct { const char *name, *url; } favorites[] = {
    {"Hacker News", "https://news.ycombinator.com/"}, {"Newest", "https://news.ycombinator.com/newest"}, {"Ask HN", "https://news.ycombinator.com/ask"},
    {"Show HN", "https://news.ycombinator.com/show"}, {"Lobsters", "https://lobste.rs/"}, {"Wikipedia", "https://en.wikipedia.org/wiki/Main_Page"},
    {"arXiv CS", "https://arxiv.org/list/cs/new"}, {"LWN", "https://lwn.net/"}, {"CNN Lite", "https://lite.cnn.com/"}, {"Gutenberg", "https://www.gutenberg.org/browse/scores/top"}};
enum { FAVORITES = sizeof favorites / sizeof *favorites };

static struct { char url[512], type[32]; int size, used, scroll; char *body; } kept[KEPT];
static char kept_store[KEPT][KEPT_SIZE + 1];
static struct { char url[512]; int scroll; } past[PAST];
static int npast, uses;
static char url[512], problem[120];
static int fetch, want_scroll, dirty, bar_dirty;
static uint64_t began;
static int took;

static int as_text(const char *type) { return begins(type, "text/plain") || find(type, "json") || find(type, "javascript"); }

static void show_problem(const char *why) {
    copy(problem, why, sizeof problem);
    dirty = bar_dirty = 1;
}

static int lost;
static void load(const char *to, int at) { // at: how far down
    lost = 0;
    static char next[512];
    copy(next, to, sizeof next); // it may point into the page
    copy(url, next, sizeof url);
    problem[0] = 0, scroll = 0, want_scroll = at, touched_page = 0, fetch = 0, took = -1;
    dirty = bar_dirty = 1;
    for (int i = 0; i < KEPT; i++) if (at >= 0 && kept[i].size && is(kept[i].url, url)) {
        kept[i].used = ++uses;
        begin_page(kept_store[i], kept[i].size, 1, as_text(kept[i].type));
        return;
    }
    if (want_scroll < 0) want_scroll = 0;
    begin_page("", 0, 0, 0);
    fetch = http_get(url);
}

static void go_to(const char *to) {
    static char next[512];
    if (!url_join(url, to, next, sizeof next)) return show_problem("This link leads somewhere this browser cannot go.");
    if (url[0]) {
        if (npast == PAST) {
            for (int i = 1; i < PAST; i++) past[i - 1] = past[i];
            npast--;
        }
        copy(past[npast].url, url, 512), past[npast++].scroll = scroll;
    }
    load(next, -1); // a link means the page as it is now
}

static void go_back(void) {
    if (npast) npast--, load(past[npast].url, past[npast].scroll);
}

static void came_in(uint64_t now) {
    int s = http_state(fetch);
    if (s == HTTP_FAILED) {
        fetch = 0, src_done = 1;
        return show_problem(http_why);
    }
    int readable = !http_type[0] || begins(http_type, "text/") || find(http_type, "html") || find(http_type, "xml") || as_text(http_type);
    if (http_size && readable && http_size > src_n) {
        if (!src_n) begin_page(http_body, 0, 0, as_text(http_type)), copy(url, http_url, sizeof url), bar_dirty = 1;
        src_n = http_size;
    }
    if (s != HTTP_DONE) return;
    fetch = 0, src_done |= 1, took = (int)((now - began) / 1000), bar_dirty = dirty = 1;
    copy(url, http_url, sizeof url);
    if (!readable) return show_problem("This is not a page with text. Pictures, films and files are for later.");
    if (http_status >= 400 && http_size < 200) show_problem(http_status == 404 ? "There is no such page." : "The site refuses to show this.");
    if (http_size > KEPT_SIZE) return;
    int k = 0;
    for (int i = 0; i < KEPT; i++) {
        if (is(kept[i].url, url)) { k = i; break; }
        if (kept[i].used < kept[k].used) k = i;
    }
    __builtin_memcpy(kept_store[k], http_body, (unsigned)http_size + 1);
    copy(kept[k].url, url, 512), copy(kept[k].type, http_type, 32);
    kept[k].size = http_size, kept[k].used = ++uses;
    if (src == http_body) src = kept_store[k]; // the next request may overwrite the other
}

// ---- the address, and typing one -----------------------------------------

static int typing, len;
static char typed[300];

static int fav_x(int i) { return 40 + i % 4 * 302; }
static int fav_y(int i) { return 140 + i / 4 * 96; }

static void start_typing(void) { typing = 1, len = 0, typed[0] = 0, keys_reset(), app_redraw(); }

static void typed_it(void) {
    static char to[700];
    int dot = 0, blank = 0, n = 0;
    typing = 0;
    app_redraw();
    if (!len) return;
    for (int i = 0; i < len; i++) dot |= typed[i] == '.', blank |= typed[i] == ' ';
    if (dot && !blank) copy(to, find(typed, "://") ? "" : "https://", 20), copy(to + slen(to), typed, 400);
    else { // words: look them up
        copy(to, "https://en.wikipedia.org/w/index.php?search=", 100);
        n = slen(to);
        for (int i = 0; i < len; i++) {
            char c = typed[i];
            if (c == ' ') to[n++] = '+';
            else if ((low(c) >= 'a' && low(c) <= 'z') || (c >= '0' && c <= '9')) to[n++] = c;
            else to[n++] = '%', to[n++] = "0123456789ABCDEF"[c >> 4], to[n++] = "0123456789ABCDEF"[c & 15];
        }
        to[n] = 0;
    }
    go_to(to);
}

static void press(int code) {
    if (code == K_HIDE) { typing = 0, app_redraw(); return; }
    if (code == K_SEND) return typed_it();
    if (code == K_BACK && len) typed[--len] = 0;
    else if (code >= 32 && len < (int)sizeof typed - 1) typed[len++] = (char)code, typed[len] = 0;
    else return;
    redraw(ADDR_X - 100, 0, W, BAR);
}

// ---- touch ---------------------------------------------------------------

enum { NONE, ON_PAGE, ON_BACK, ON_ADDR, ON_GO, ON_FAV };
static int held, held_link, down_x, down_y, drag_scroll, moved, last_y, fav;
static float speed;
static uint64_t last_at;

static int most(void) { return page_h + 60 > H - BAR ? page_h + 60 - (H - BAR) : 0; }

static int first_run(int y) { // the first run whose baseline is below y
    int a = 0, b = nruns;
    while (a < b) {
        int m = (a + b) / 2;
        if (runs[m].y < y) a = m + 1;
        else b = m;
    }
    return a;
}

static int link_at(int x, int y) { // the nearest one a finger may have meant
    int best = 0, near = 30 * 30;
    y += scroll - BAR;
    for (int i = first_run(y - 60); i < nruns && runs[i].y < y + 80; i++) {
        const Run *r = &runs[i];
        if (!r->link) continue;
        int dx = x < r->x ? r->x - x : x > r->x + r->w ? x - r->x - r->w : 0, mid = r->y - 9, dy = y > mid ? y - mid : mid - y;
        dy = dy > 14 ? dy - 14 : 0;
        if (dx * dx + dy * dy < near) near = dx * dx + dy * dy, best = r->link;
    }
    return best;
}

static void set_scroll(int to) {
    if (to > most()) to = most(), speed = 0;
    if (to < 0) to = 0, speed = 0;
    if (to != scroll) scroll = to, dirty = 1;
}

static void touch(int type, int x, int y, uint64_t now) {
    if (typing) {
        if (type == DOWN) {
            if (y >= KB_Y - 6) return press(keys_down(x, y, now));
            held = NONE;
            for (int i = 0; i < FAVORITES; i++) if (hits(x, y, fav_x(i), fav_y(i), 290, 84)) held = ON_FAV, fav = i, redraw(fav_x(i), fav_y(i), 290, 84);
            if (hits(x, y, BACK_X, 0, ADDR_X - BACK_X - 6, BAR)) held = ON_BACK;
        }
        if (type != UP) return;
        keys_up();
        if (held == ON_BACK && hits(x, y, BACK_X, 0, ADDR_X - BACK_X, BAR + 20)) typing = 0, app_redraw(); // to the page behind it
        else if (held == ON_FAV && hits(x, y, fav_x(fav), fav_y(fav), 290, 84)) typing = 0, app_redraw(), go_to(favorites[fav].url);
        else if (held == ON_FAV) redraw(fav_x(fav), fav_y(fav), 290, 84);
        held = NONE;
        return;
    }
    if (type == DOWN) {
        held = y >= BAR ? ON_PAGE : x < BACK_X ? NONE : x < ADDR_X - 6 ? ON_BACK : x < GO_X - 6 ? ON_ADDR : ON_GO;
        down_x = x, down_y = last_y = y, drag_scroll = scroll, last_at = now;
        moved = held == ON_PAGE && (speed > 60 || speed < -60); // it stops the page, not a tap
        speed = 0;
        held_link = held == ON_PAGE && !moved ? link_at(x, y) : 0;
        if (held_link) dirty = 1;
        if (held > ON_PAGE) bar_dirty = 1;
        return;
    }
    if (type == MOVE && held == ON_PAGE) {
        if (!moved && y - down_y < 14 && down_y - y < 14) return;
        if (!moved) moved = touched_page = 1, dirty = 1, held_link = 0;
        if (now > last_at) {
            float v = (float)(last_y - y) * 1e6f / (float)(now - last_at);
            speed = speed * 0.5f + v * 0.5f;
        }
        last_y = y, last_at = now;
        float keep = speed;
        set_scroll(drag_scroll + down_y - y);
        speed = keep;
        return;
    }
    if (type != UP) return;
    int was = held, link = held_link;
    held = NONE, held_link = 0;
    if (was > ON_PAGE) bar_dirty = 1;
    if (link) dirty = 1;
    if (was == ON_PAGE) {
        if (now - last_at > 60000) speed = 0; // it lay still
        if (!moved && link) go_to(text + links[link]);
    } else speed = 0;
    if (was == ON_BACK && hits(x, y, BACK_X, 0, ADDR_X - BACK_X, BAR + 20)) go_back();
    if (was == ON_ADDR && hits(x, y, ADDR_X, 0, GO_X - ADDR_X, BAR + 20)) start_typing();
    if (was == ON_GO && hits(x, y, GO_X - 20, 0, W, BAR + 20)) {
        if (fetch) fetch = 0, src_done = 1, http_get(""), bar_dirty = 1;
        else load(url, -1);
    }
}

// ---- drawing -------------------------------------------------------------

static const uint32_t PAPER = 0x0f1218;

static void draw_bar(uint64_t now) {
    static char line[90];
    gfx_fill(0, 0, W, BAR, 0x1a1f2b, 255);
    draw_home_button(255, 0);
    gfx_round(BACK_X, 24, 92, 72, 24, 0xffffff, held == ON_BACK ? 90 : 26);
    int a = npast ? 255 : 70;
    gfx_line(BACK_X + 54, 42, BACK_X + 34, 60, 7, 0xffffff, a), gfx_line(BACK_X + 34, 60, BACK_X + 54, 78, 7, 0xffffff, a);
    gfx_round(ADDR_X, 24, GO_X - ADDR_X - 14, 72, 24, 0xffffff, held == ON_ADDR ? 70 : 26);
    const char *s = typing ? typed : title[0] ? title : url;
    if (!typing && !title[0] && find(s, "://")) s = find(s, "://") + 3;
    if (typing) while (gfx_text_w(F_UI, s) > GO_X - ADDR_X - 80) s++;
    copy(line, s, sizeof line);
    for (int n = slen(line); gfx_text_w(F_UI, line) > GO_X - ADDR_X - 60 && n > 3;) line[--n] = 0, line[n - 1] = line[n - 2] = '.';
    int x = gfx_text(F_UI, ADDR_X + 26, 72, LEFT, typing && !len ? "Address, or words to look up" : line, 0xffffff, typing && !len ? 110 : 255);
    if (typing) gfx_fill(len ? x + 3 : ADDR_X + 22, 40, 3, 40, 0x8fa2ff, 255);
    if (typing) return;
    gfx_round(GO_X, 24, 84, 72, 24, 0xffffff, held == ON_GO ? 90 : 26);
    int cx = GO_X + 42;
    if (fetch) {
        gfx_line(cx - 13, 47, cx + 13, 73, 6, 0xffffff, 255), gfx_line(cx + 13, 47, cx - 13, 73, 6, 0xffffff, 255);
        int p = (int)((now - began) / 4000 % (W + 300)) - 300;
        gfx_fill(p, BAR - 5, 300, 5, 0x8fa2ff, 255);
    } else {
        gfx_round(cx - 19, 41, 38, 38, 19, 0xffffff, 255), gfx_round(cx - 13, 47, 26, 26, 13, 0x40444e, 255);
        gfx_fill(cx + 4, 39, 18, 18, 0x40444e, 255);
        gfx_line(cx + 6, 52, cx + 18, 52, 6, 0xffffff, 255), gfx_line(cx + 18, 40, cx + 18, 52, 6, 0xffffff, 255);
    }
}

static void draw_page(void) {
    static const uint32_t color[4] = {0xd5dae4, 0x8b93a5, 0xffffff, 0xb8e0c0};
    gfx_fill(0, BAR, W, H - BAR, PAPER, 255);
    for (int i = first_run(scroll - 20); i < nruns && runs[i].y - scroll < H - BAR + 60; i++) {
        const Run *r = &runs[i];
        int y = r->y - scroll + BAR, on = r->link && r->link == held_link;
        if (on) gfx_round(r->x - 6, y - tall(r->font) * 3 / 4, r->w + 12, tall(r->font), 10, 0x3d5afe, 200);
        gfx_text(r->font, r->x, y, LEFT, text + r->text, r->link && !on ? (r->look == DIM ? 0x7f97c8 : r->look == HEAD ? 0xdfe6ff : 0x8ab4ff) : color[r->look], 255);
    }
    if (problem[0]) {
        gfx_round(140, 300, 1000, 190, 36, 0x2a2f3d, 255);
        gfx_text(F_DATE, W / 2, 384, CENTER, "Cannot show this page", 0xffffff, 255);
        int k = slen(problem);
        char b[120];
        copy(b, problem, sizeof b);
        b[0] = b[0] >= 'a' && b[0] <= 'z' ? b[0] - 32 : b[0];
        gfx_text(k > 60 ? F_SMALL : F_UI, W / 2, 446, CENTER, b, 0xb9bfe0, 255);
    } else if (!nruns && fetch) gfx_text(F_UI, W / 2, 440, CENTER, "Loading", 0x8b93a5, 255);
    int max = most();
    if (max) {
        int room = H - BAR - 16, bar = room * (H - BAR) / (page_h + 60);
        if (bar < 40) bar = 40;
        gfx_round(W - 14, BAR + 8 + (int)((long long)(room - bar) * scroll / max), 6, bar, 3, 0xffffff, 80);
    }
}

static void open(uint64_t now) {
    began = now;
    held = NONE, typing = 0, speed = 0;
    dirty = bar_dirty = 1;
    if (!url[0]) load(favorites[0].url, 0);
}

// Something else is about to be fetched into the place where a very large page still lies: load it again later.
static int lost_at;

void web_lost(void) {
    if (src != http_body || !src_n || lost) return;
    lost = 1, lost_at = scroll;
    begin_page("", 0, 0, 0);
}

static int draw(uint64_t now, int force) {
    if (lost) lost = 0, load(url, lost_at);
    static uint64_t last, stripe;
    static int was_fetch;
    if (fetch && !was_fetch) began = now;
    was_fetch = fetch;
    if (fetch) came_in(now);
    for (int i = 0; i < 4 && lay_out(48 * 1024); i++) if (page_h > scroll) dirty |= i == 0 || src_done;
    if (want_scroll && (most() >= want_scroll || laid_out())) scroll = want_scroll > most() ? most() : want_scroll, want_scroll = 0, dirty = 1;
    if (typing) {
        if (keys_repeat(now)) press(K_BACK);
        dirty = bar_dirty = 0;
        if (!redraw_next(force)) return 0;
        gfx_fill(0, BAR, W, KB_Y - BAR, PAPER, 255);
        draw_bar(now);
        for (int i = 0; i < FAVORITES; i++) {
            gfx_round(fav_x(i), fav_y(i), 290, 84, 24, 0xffffff, held == ON_FAV && fav == i ? 90 : 26);
            gfx_text(F_UI, fav_x(i) + 145, fav_y(i) + 54, CENTER, favorites[i].name, 0xffffff, 255);
        }
        keys_draw("Go", "Close", 0x3d5afe, 0x8fa2ff, !len);
        return 1;
    }
    if (held != ON_PAGE && speed) { // rolls on
        float dt = last && now - last < 100000 ? (float)(now - last) / 1e6f : 0.016f;
        static float rest;
        float go = speed * dt + rest;
        rest = go - (float)(int)go;
        set_scroll(scroll + (int)go);
        speed *= 1 - 2.2f * dt;
        if (speed < 25 && speed > -25) speed = 0;
    }
    last = now;
    if (fetch && now - stripe > 33000) stripe = now, bar_dirty = 1;
    if (force) dirty = bar_dirty = 1;
    if (!dirty && !bar_dirty) return 0;
    if (!force) gfx_clip(0, dirty ? (bar_dirty ? 0 : BAR) : 0, W, dirty ? H : BAR);
    if (dirty) draw_page();
    if (bar_dirty || dirty) draw_bar(now); // over what scrolled out
    dirty = bar_dirty = 0;
    return 1;
}

void web_show(const char *html, int n) { load("http://a.test/x/y?z", 0), fetch = 0, begin_page(html, n, 1, 0); } // for the tests
int web_busy(void) { return fetch || speed != 0 || !laid_out(); } // for the tests
void web_go(const char *to) { typing = 0, go_to(to); }

const App web_app = {open, touch, draw};
