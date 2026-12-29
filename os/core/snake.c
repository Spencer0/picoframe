#include "app.h"
#include "gfx.h"
#include "plat.h"

enum { N = 18, CELLPX = 40, BOARD = N * CELLPX, BX = W - BOARD - 40, BY = 40, SWIPE = 45 };
enum { NX = 60, NY = 640, NW = 380, NH = 96, MAGIC = 0x4b414e53 };

static struct { uint32_t magic, best; } sv;
static uint8_t body[N * N][2]; // [0] is the tail, [len - 1] the head
static int len, dir, queued, food_x, food_y, over, started, dirty, swiped, sx, sy, new_down;
static uint32_t rng;
static uint64_t next_step;

static const signed char DX[4] = {-1, 1, 0, 0}, DY[4] = {0, 0, -1, 1}; // left, right, up, down

static uint32_t rnd(void) {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    return rng ^= rng << 5;
}

static int on_snake(int x, int y, int skip_tail) {
    for (int i = skip_tail ? 1 : 0; i < len; i++)
        if (body[i][0] == x && body[i][1] == y) return 1;
    return 0;
}

static void place_food(void) {
    int free_cells = N * N - len;
    if (free_cells <= 0) return;
    int k = (rnd() >> 8) % free_cells;
    for (int i = 0; i < N * N; i++) {
        int x = i % N, y = i / N;
        if (on_snake(x, y, 0)) continue;
        if (k-- == 0) {
            food_x = x, food_y = y;
            return;
        }
    }
}

static int step_us(void) {
    int us = 150000 - (len - 3) * 3000;
    return us < 70000 ? 70000 : us;
}

static void new_game(uint64_t now) {
    len = 3;
    for (int i = 0; i < 3; i++) body[i][0] = 7 + i, body[i][1] = N / 2;
    dir = queued = 1;
    over = started = new_down = 0;
    rng ^= (uint32_t)now | 1;
    place_food();
    dirty = 2; // 1: the board changed, 2: the left side too
}

static void die(void) {
    over = 1;
    dirty = 2;
    if ((uint32_t)(len - 3) > sv.best) {
        sv.best = len - 3;
        plat_save("snake", &sv, sizeof sv);
    }
}

static void advance(uint64_t now) {
    dir = queued;
    int hx = body[len - 1][0] + DX[dir], hy = body[len - 1][1] + DY[dir];
    int eat = hx == food_x && hy == food_y;
    if (hx < 0 || hy < 0 || hx >= N || hy >= N || on_snake(hx, hy, !eat)) return die();
    if (!eat) {
        for (int i = 1; i < len; i++) body[i - 1][0] = body[i][0], body[i - 1][1] = body[i][1];
        len--;
    }
    body[len][0] = hx, body[len][1] = hy;
    len++;
    if (eat) {
        if (len == N * N) return die(); // the board is full: a perfect game
        place_food();
    }
    next_step = now + step_us();
    dirty |= eat ? 2 : 1;
}

static void open(uint64_t now) {
    if (!plat_load("snake", &sv, sizeof sv) || sv.magic != MAGIC) {
        Clock c;
        plat_clock(&c);
        sv.magic = MAGIC;
        sv.best = 0;
        rng = 0x9e3779b9u ^ (uint32_t)(c.ms + c.sec * 1000 + c.min * 60000 + c.mday * 7919);
    }
    if (!rng) rng = 0x9e3779b9;
    new_game(now);
    swiped = 1;
}

static void turn(int d) {
    // Never straight back into the neck. Judged against the last direction moved.
    if ((d ^ 1) == dir && d != dir) return;
    if (d == dir) return;
    queued = d;
}

static void touch(int type, int x, int y, uint64_t now) {
    int in_new = hits(x, y, NX, NY, NW, NH);
    if (type == DOWN) {
        sx = x;
        sy = y;
        swiped = 0;
        new_down = in_new;
        if (in_new) dirty = 2;
    }
    if (new_down) {
        if (type != UP) return;
        new_down = 0;
        dirty = 2;
        if (in_new) new_game(now);
        return;
    }
    int dx = x - sx, dy = y - sy, ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    if (!swiped && (ax > SWIPE || ay > SWIPE) && !over) {
        swiped = 1;
        int d = ax > ay ? dx > 0 : dy > 0 ? 3 : 2;
        if (!started) { // the first swipe starts it, but never into the tail
            if (d == 0) return;
            started = 1;
            next_step = now + step_us();
            queued = d;
            dirty = 2;
            return;
        }
        turn(d);
    }
}

static void cell(int x, int y, int inset, int r, uint32_t c) {
    gfx_round(BX + x * CELLPX + inset, BY + y * CELLPX + inset, CELLPX - 2 * inset, CELLPX - 2 * inset, r, c, 255);
}

static void box(int x, const char *label, unsigned v) {
    char s[12];
    put_num(s, v, 1);
    gfx_round(x, 330, 180, 130, 24, 0xffffff, 24);
    gfx_text(F_UI, x + 90, 374, CENTER, label, 0xb9bfe0, 255);
    gfx_text(F_DATE, x + 90, 438, CENTER, s, 0xffffff, 255);
}

static int draw(uint64_t now, int force) {
    if (started && !over && now >= next_step) advance(now);
    if (!force && !dirty) return 0;
    // While it runs, most steps change only the board.
    if (!force && dirty == 1) gfx_left = BX - 4;
    dirty = 0;

    gfx_gradient(0x10241f, 0x08120f);
    draw_home_button(255, 0);
    gfx_text(F_TITLE, 60, 260, LEFT, "Snake", 0xffffff, 255);
    box(60, "Score", len - 3);
    box(260, "Best", sv.best);
    const char *hint = over ? "Crashed" : started ? "Eat the red dots" : "Swipe to start";
    gfx_text(F_UI, 60, 540, LEFT, hint, over ? 0xff9a7a : 0xa8d8c4, 255);
    gfx_round(NX, NY, NW, NH, 28, 0x1fa37a, new_down ? 190 : 255);
    gfx_text(F_UI, NX + NW / 2, NY + NH / 2 + 12, CENTER, "New game", 0xffffff, 255);

    gfx_round(BX, BY, BOARD, BOARD, 30, 0x16332b, 255);
    cell(food_x, food_y, 8, 16, 0xff4d5e);
    for (int i = 0; i < len; i++) {
        int head = i == len - 1;
        uint32_t c = head ? 0xfff176 : gfx_mix(0x1fa37a, 0x7be8b0, i * 255 / (len > 1 ? len - 1 : 1));
        cell(body[i][0], body[i][1], head ? 2 : 3, head ? 14 : 10, over ? gfx_mix(c, 0x888888, 140) : c);
    }
    if (over) {
        gfx_round(BX, BY, BOARD, BOARD, 30, 0x08120f, 150);
        gfx_text(F_TITLE, BX + BOARD / 2, BY + BOARD / 2 + 30, CENTER, "Game over", 0xffffff, 255);
    }
    return 1;
}

const App snake_app = {open, touch, draw};

// For tests on the PC: true when the game has ended.
int snake_over(void) { return over; }
