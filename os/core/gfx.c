#include "gfx.h"

typedef struct { uint32_t off; int16_t w, h, ox, oy, adv; } Glyph;
typedef struct { uint16_t first, lo, hi, cap; } Font;
#define FONT_DATA
#include "font_table.h"

extern const uint8_t font_bin[];
uint32_t *gfx_px;
int gfx_left, gfx_top, gfx_right = W, gfx_bottom = H;

void gfx_clip(int left, int top, int right, int bottom) {
    gfx_left = left < 0 ? 0 : left;
    gfx_top = top < 0 ? 0 : top;
    gfx_right = right > W ? W : right;
    gfx_bottom = bottom > H ? H : bottom;
}

// One landscape column is one run of memory: down the screen is +1.
static inline uint32_t *col(int x) { return gfx_px + (W - 1 - x) * H; }

static inline uint32_t blend(uint32_t d, uint32_t s, uint32_t a) { // a from 0 to 256
    uint32_t rb = d & 0xff00ff, g = d & 0x00ff00;
    rb += (((s & 0xff00ff) - rb) * a) >> 8;
    g += (((s & 0x00ff00) - g) * a) >> 8;
    return (rb & 0xff00ff) | (g & 0x00ff00);
}

static inline uint32_t a256(int a) { return a + (a >> 7); }

uint32_t gfx_mix(uint32_t from, uint32_t to, int t) { return blend(from, to, a256(t)); }

static float root(float v) { return v <= 0 ? 0 : __builtin_sqrtf(v); }

void gfx_gradient(uint32_t top, uint32_t bottom) {
    static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    int x0 = gfx_left;
    for (int k = 0; k < 4 && x0 + k < gfx_right; k++) {
        uint32_t *p = col(x0 + k);
        for (int y = gfx_top; y < gfx_bottom; y++) {
            uint32_t c = 0;
            for (int s = 0; s < 24; s += 8) {
                int a = (top >> s) & 255, b = (bottom >> s) & 255;
                int v = a * 256 + (b - a) * 256 * y / (H - 1) + bayer[(x0 + k) & 3][y & 3] * 16;
                v >>= 8;
                c |= (uint32_t)(v > 255 ? 255 : v) << s;
            }
            p[y] = c;
        }
    }
    for (int x = x0 + 4; x < gfx_right; x++)
        __builtin_memcpy(col(x) + gfx_top, col(x0 + ((x - x0) & 3)) + gfx_top, (gfx_bottom - gfx_top) * 4);
}

void gfx_fill(int x, int y, int w, int h, uint32_t c, int a) {
    int x1 = x + w, y1 = y + h;
    if (x < gfx_left) x = gfx_left;
    if (y < gfx_top) y = gfx_top;
    if (x1 > gfx_right) x1 = gfx_right;
    if (y1 > gfx_bottom) y1 = gfx_bottom;
    uint32_t t = a256(a);
    for (; x < x1; x++) {
        uint32_t *p = col(x);
        if (a >= 255) for (int j = y; j < y1; j++) p[j] = c;
        else for (int j = y; j < y1; j++) p[j] = blend(p[j], c, t);
    }
}

static inline void dot(int x, int y, uint32_t c, float cover, int a) {
    if (cover <= 0 || x < gfx_left || y < gfx_top || x >= gfx_right || y >= gfx_bottom) return;
    if (cover > 1) cover = 1;
    uint32_t *p = col(x) + y;
    *p = blend(*p, c, (uint32_t)(cover * a256(a)));
}

void gfx_round(int x, int y, int w, int h, int r, uint32_t c, int a) {
    if (w <= 0 || h <= 0 || x >= gfx_right || x + w <= gfx_left || y >= gfx_bottom || y + h <= gfx_top) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    gfx_fill(x + r, y, w - 2 * r, h, c, a);
    gfx_fill(x, y + r, r, h - 2 * r, c, a);
    gfx_fill(x + w - r, y + r, r, h - 2 * r, c, a);
    for (int i = 0; i < r; i++)
        for (int j = 0; j < r; j++) {
            float dx = r - i - 0.5f, dy = r - j - 0.5f, cov = r - root(dx * dx + dy * dy) + 0.5f;
            dot(x + i, y + j, c, cov, a);
            dot(x + w - 1 - i, y + j, c, cov, a);
            dot(x + i, y + h - 1 - j, c, cov, a);
            dot(x + w - 1 - i, y + h - 1 - j, c, cov, a);
        }
}

void gfx_line(float x0, float y0, float x1, float y1, float width, uint32_t c, int a) {
    float r = width / 2, dx = x1 - x0, dy = y1 - y0, len = dx * dx + dy * dy;
    int ax = (int)((x0 < x1 ? x0 : x1) - r - 1), bx = (int)((x0 > x1 ? x0 : x1) + r + 2);
    int ay = (int)((y0 < y1 ? y0 : y1) - r - 1), by = (int)((y0 > y1 ? y0 : y1) + r + 2);
    if (ax < gfx_left) ax = gfx_left;
    if (ay < gfx_top) ay = gfx_top;
    if (bx > gfx_right) bx = gfx_right;
    if (by > gfx_bottom) by = gfx_bottom;
    for (int x = ax; x < bx; x++)
        for (int y = ay; y < by; y++) {
            float px = x + 0.5f - x0, py = y + 0.5f - y0, t = len > 0 ? (px * dx + py * dy) / len : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            px -= t * dx;
            py -= t * dy;
            dot(x, y, c, r - root(px * px + py * py) + 0.5f, a);
        }
}

// Columns are stored right to left, so the box is copied from its right edge.
// Both ways write upwards through screen memory, the way the panel scans it.
void gfx_copy(uint32_t *screen, int flipped) {
    // The top byte is opacity on some screens, so make every pixel solid.
    int n = gfx_bottom - gfx_top;
    for (int k = 0; k < gfx_right - gfx_left; k++) {
        int x = flipped ? gfx_left + k : gfx_right - 1 - k;
        const uint32_t *restrict s = col(x) + gfx_top;
        uint32_t *restrict d = flipped ? screen + x * H + H - gfx_bottom : screen + (W - 1 - x) * H + gfx_top;
        if (flipped) for (int i = 0; i < n; i++) d[i] = s[n - 1 - i] | 0xff000000;
        else for (int i = 0; i < n; i++) d[i] = s[i] | 0xff000000;
    }
}

void gfx_crescent(float cx, float cy, float r, uint32_t c, int a) {
    for (int x = (int)(cx - r - 1); x < cx + r + 1; x++)
        for (int y = (int)(cy - r - 1); y < cy + r + 1; y++) {
            float px = x + 0.5f - cx, py = y + 0.5f - cy, qx = px - r * 0.45f, qy = py + r * 0.3f;
            float in = r - root(px * px + py * py) + 0.5f, cut = r * 0.85f - root(qx * qx + qy * qy) + 0.5f;
            in = in > 1 ? 1 : in;
            cut = cut < 0 ? 0 : cut > 1 ? 1 : cut;
            dot(x, y, c, in * (1 - cut), a);
        }
}

static const Glyph *glyph(const Font *f, char ch) {
    unsigned u = (unsigned char)ch;
    return u < f->lo || u > f->hi ? 0 : &glyphs[f->first + u - f->lo];
}

int gfx_text_w(int font, const char *s) {
    int w = 0;
    for (; *s; s++) {
        const Glyph *g = glyph(&fonts[font], *s);
        if (g) w += g->adv;
    }
    return w;
}

int gfx_cap(int font) { return fonts[font].cap; }

int gfx_text(int font, int x, int baseline, int align, const char *s, uint32_t c, int a) {
    uint32_t t = a256(a);
    if (align) x -= gfx_text_w(font, s) / (align == CENTER ? 2 : 1);
    for (; *s; s++) {
        const Glyph *g = glyph(&fonts[font], *s);
        if (!g) continue;
        const uint8_t *m = font_bin + g->off;
        int top = baseline + g->oy, j0 = top < gfx_top ? gfx_top - top : 0;
        int j1 = top + g->h > gfx_bottom ? gfx_bottom - top : g->h;
        for (int i = 0; i < g->w; i++, m += g->h) {
            int px = x + g->ox + i;
            if (px < gfx_left || px >= gfx_right) continue;
            uint32_t *p = col(px) + top;
            for (int j = j0; j < j1; j++)
                if (m[j]) p[j] = blend(p[j], c, (a256(m[j]) * t) >> 8);
        }
        x += g->adv;
    }
    return x;
}
