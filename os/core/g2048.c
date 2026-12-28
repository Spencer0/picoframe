#include "app.h"
#include "gfx.h"
#include "plat.h"

enum { BOARD = 720, BX = W - BOARD - 40, BY = 40, PAD = 14, CELL = (BOARD - 5 * PAD) / 4 };
enum { SLIDE_US = 110000, POP_US = 140000, SWIPE = 45, NX = 60, NY = 640, NW = 380, NH = 96 };

static struct {
    uint32_t magic, rng, score, best;
    uint8_t cells[16]; // 0 is empty, otherwise the tile is 2 to this power
} g;

static Slide slides[16];
static int nslides, spawned, dirty, swiped, sx, sy, confirm, over, new_down;
static unsigned merged_mask;
static uint64_t t0, confirm_until;

// ---- rules ----

static int at(int dir, int line, int k) { // k counts from the wall tiles move towards
    switch (dir) {
    case 0: return line * 4 + k;           // left
    case 1: return line * 4 + 3 - k;       // right
    case 2: return k * 4 + line;           // up
    default: return (3 - k) * 4 + line;    // down
    }
}

int g2048_move(uint8_t cells[16], int dir, Slide *s, int *count, unsigned *gain) {
    uint8_t out[16] = {0};
    int moved = 0, n = 0;
    *gain = 0;
    for (int line = 0; line < 4; line++) {
        int put = 0, can_merge = 0;
        for (int k = 0; k < 4; k++) {
            int from = at(dir, line, k), v = cells[from];
            if (!v) continue;
            int merge = can_merge && out[at(dir, line, put - 1)] == v;
            int to = at(dir, line, merge ? put - 1 : put);
            if (merge) {
                out[to] = v + 1;
                *gain += 1u << (v + 1);
                can_merge = 0; // a tile merges once per move
            } else {
                out[to] = v;
                put++;
                can_merge = 1;
            }
            s[n++] = (Slide){from, to, v, merge};
            moved |= from != to;
        }
    }
    *count = n;
    if (moved) __builtin_memcpy(cells, out, 16);
    return moved;
}

int g2048_stuck(const uint8_t c[16]) {
    for (int i = 0; i < 16; i++) {
        if (!c[i]) return 0;
        if ((i & 3) < 3 && c[i] == c[i + 1]) return 0;
        if (i < 12 && c[i] == c[i + 4]) return 0;
    }
    return 1;
}

static uint32_t rnd(void) {
    g.rng ^= g.rng << 13;
    g.rng ^= g.rng >> 17;
    return g.rng ^= g.rng << 5;
}

static int spawn(void) {
    int empty[16], n = 0;
    for (int i = 0; i < 16; i++)
        if (!g.cells[i]) empty[n++] = i;
    if (!n) return -1;
    int i = empty[(rnd() >> 8) % n];
    g.cells[i] = (rnd() >> 8) % 10 ? 1 : 2; // one in ten is a 4
    return i;
}

static void save(void) { plat_save("2048", &g, sizeof g); }

static void new_game(uint64_t now) {
    __builtin_memset(g.cells, 0, 16);
    g.score = 0;
    g.rng ^= (uint32_t)now;
    if (!g.rng) g.rng = 0x9e3779b9;
    spawn();
    spawn();
    over = confirm = nslides = 0;
    spawned = -1;
    merged_mask = 0;
    dirty = 1;
    save();
}

static void move(int dir, uint64_t now) {
    unsigned gain;
    Slide s[16];
    int n;
    if (over || !g2048_move(g.cells, dir, s, &n, &gain)) return;
    __builtin_memcpy(slides, s, sizeof s);
    nslides = n;
    merged_mask = 0;
    for (int i = 0; i < n; i++)
        if (s[i].merged) merged_mask |= 1u << s[i].to;
    g.score += gain;
    if (g.score > g.best) g.best = g.score;
    spawned = spawn();
    over = g2048_stuck(g.cells);
    confirm = 0;
    t0 = now;
    dirty = 1;
    save();
}

// ---- screen ----

static void open(uint64_t now) {
    if (!plat_load("2048", &g, sizeof g) || g.magic != 0x32303438) {
        Clock c;
        plat_clock(&c);
        __builtin_memset(&g, 0, sizeof g);
        g.magic = 0x32303438;
        g.rng = 0x9e3779b9u ^ (uint32_t)(c.ms + c.sec * 1000 + c.min * 60000 + c.mday * 7919);
        new_game(now);
    }
    over = g2048_stuck(g.cells);
    nslides = confirm = new_down = 0;
    spawned = -1;
    merged_mask = 0;
    swiped = 1;
    dirty = 1;
}

static void touch(int type, int x, int y, uint64_t now) {
    int in_new = hits(x, y, NX, NY, NW, NH);
    if (type == DOWN) {
        sx = x;
        sy = y;
        swiped = 0;
        new_down = in_new;
        dirty |= in_new;
    }
    if (new_down) {
        if (type != UP) return;
        new_down = 0;
        dirty = 1;
        if (!in_new) return;
        if (over || confirm || !g.score) new_game(now);
        else {
            confirm = 1;
            confirm_until = now + 3000000;
        }
        return;
    }
    // Move as soon as the direction is clear, without waiting for the finger to lift.
    int dx = x - sx, dy = y - sy, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (!swiped && (ax > SWIPE || ay > SWIPE)) {
        swiped = 1;
        move(ax > ay ? dx > 0 : dy > 0 ? 3 : 2, now);
    }
}

static void tile(float cx, float cy, int v, float scale) {
    static const uint32_t col[] = {0x2a3050, 0xe9e4f0, 0xd9ccef, 0x9f8cf0, 0x7f6af2, 0x5c4be0, 0x3f7df0,
                                   0x20a4d8, 0x18b89a, 0x4cc255, 0xf2b632, 0xf2703a, 0xe83e6b};
    uint32_t c = v < 13 ? col[v] : 0x111111;
    int size = (int)(CELL * scale + 0.5f), x = (int)(cx - size * 0.5f + 0.5f), y = (int)(cy - size * 0.5f + 0.5f);
    gfx_round(x, y, size, size, 22, c, 255);
    if (scale < 0.6f) return;
    char s[12];
    put_num(s, 1u << v, 1);
    int font = v < 10 ? F_TILE : F_TILE_S;
    gfx_text(font, (int)cx, (int)cy + gfx_cap(font) / 2, CENTER, s, v < 3 ? 0x3a3357 : 0xffffff, 255);
}

static float cell_x(int i) { return BX + PAD + (i & 3) * (CELL + PAD) + CELL * 0.5f; }
static float cell_y(int i) { return BY + PAD + (i >> 2) * (CELL + PAD) + CELL * 0.5f; }

static void box(int x, const char *label, unsigned v) {
    char s[12];
    put_num(s, v, 1);
    gfx_round(x, 330, 180, 130, 24, 0xffffff, 24);
    gfx_text(F_UI, x + 90, 374, CENTER, label, 0xb9bfe0, 255);
    int font = gfx_text_w(F_DATE, s) < 164 ? F_DATE : F_UI;
    gfx_text(font, x + 90, 438, CENTER, s, 0xffffff, 255);
}

static int draw(uint64_t now, int force) {
    if (confirm && now > confirm_until) {
        confirm = 0;
        dirty = 1;
    }
    int animating = nslides > 0;
    if (!force && !dirty && !animating) return 0;
    // While tiles move only the board changes, so leave the left side alone.
    if (!force && !dirty) gfx_left = BX - 4;
    dirty = 0;
    int64_t t = (int64_t)(now - t0);

    gfx_gradient(0x171a30, 0x0d0f1e);
    draw_home_button(255, 0);
    gfx_text(F_TITLE, 60, 260, LEFT, "2048", 0xffffff, 255);
    box(60, "Score", g.score);
    box(260, "Best", g.best);
    const char *hint = over ? "No moves left" : "Swipe to join tiles";
    gfx_text(F_UI, 60, 540, LEFT, hint, over ? 0xff9a7a : 0xb9bfe0, 255);
    gfx_round(NX, NY, NW, NH, 28, confirm ? 0xe83e6b : 0x5c4be0, new_down ? 190 : 255);
    gfx_text(F_UI, NX + NW / 2, NY + NH / 2 + 12, CENTER, confirm ? "Tap again to restart" : "New game", 0xffffff, 255);

    gfx_round(BX, BY, BOARD, BOARD, 34, 0x20243f, 255);
    for (int i = 0; i < 16; i++)
        gfx_round((int)(cell_x(i) - CELL * 0.5f), (int)(cell_y(i) - CELL * 0.5f), CELL, CELL, 22, 0x2a3050, 255);

    if (animating && t < SLIDE_US) {
        float u = t < 0 ? 0 : (float)t / SLIDE_US;
        u = 1 - (1 - u) * (1 - u);
        for (int i = 0; i < nslides; i++) {
            Slide s = slides[i];
            tile(cell_x(s.from) + (cell_x(s.to) - cell_x(s.from)) * u,
                 cell_y(s.from) + (cell_y(s.to) - cell_y(s.from)) * u, s.val, 1);
        }
        return 1;
    }
    float u = animating ? (float)(t - SLIDE_US) / POP_US : 1;
    if (u >= 1) {
        u = 1;
        nslides = 0; // this frame shows the final picture
    }
    for (int i = 0; i < 16; i++)
        if (g.cells[i] && !(merged_mask >> i & 1)) tile(cell_x(i), cell_y(i), g.cells[i], i == spawned ? u : 1);
    for (int i = 0; i < 16; i++) // merged tiles bulge, so they go on top
        if (g.cells[i] && merged_mask >> i & 1) tile(cell_x(i), cell_y(i), g.cells[i], 1 + 0.5f * u * (1 - u));
    if (over && u >= 1) {
        gfx_round(BX, BY, BOARD, BOARD, 34, 0x0d0f1e, 215);
        gfx_text(F_TITLE, BX + BOARD / 2, BY + BOARD / 2 + 30, CENTER, "Game over", 0xffffff, 255);
    }
    return 1;
}

const App g2048_app = {open, touch, draw};
