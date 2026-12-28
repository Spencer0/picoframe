// PC build: tests the 2048 rules and the touch paths, and saves pictures of each
// screen, using the same app code as the frame.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/app.h"
#include "../core/gfx.h"
#include "../core/plat.h"

static Clock fake = {2026, 11, 28, 1, 14, 8, 37, 900};
static struct { char name[16]; char data[256]; int len; } files[8];
static int fails, checks;

void plat_clock(Clock *c) { *c = fake; }
void plat_log(const char *s) { puts(s); }
int plat_load(const char *name, void *buf, int len) {
    for (int i = 0; i < 8; i++)
        if (!strcmp(files[i].name, name) && files[i].len == len) return memcpy(buf, files[i].data, len), 1;
    return 0;
}
void plat_save(const char *name, const void *buf, int len) {
    int i = 0;
    while (files[i].name[0] && strcmp(files[i].name, name)) i++;
    strcpy(files[i].name, name);
    memcpy(files[i].data, buf, files[i].len = len);
}

#define CHECK(x) (checks++, (x) ? 0 : (fails++, printf("FAILED line %d: %s\n", __LINE__, #x)))

static void shot(const char *dir, const char *name) {
    char path[300];
    snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6 %d %d 255\n", W, H);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint32_t c = gfx_px[(W - 1 - x) * H + y];
            fputc(c >> 16, f), fputc(c >> 8, f), fputc(c, f);
        }
    fclose(f);
}

static int row(const char *in, const char *want, int dir, unsigned gain, int moved) {
    uint8_t c[16] = {0};
    Slide s[16];
    int n;
    unsigned got;
    for (int i = 0; i < 4; i++) c[dir < 2 ? i : i * 4] = in[i] - '0';
    int m = g2048_move(c, dir, s, &n, &got);
    for (int i = 0; i < 4; i++)
        if (c[dir < 2 ? i : i * 4] != want[i] - '0') return 0;
    return m == moved && got == gain;
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    gfx_px = malloc(W * H * 4);

    CHECK(row("1100", "2000", 0, 4, 1));
    CHECK(row("1111", "2200", 0, 8, 1)); // two pairs, not one chain
    CHECK(row("1111", "0022", 1, 8, 1));
    CHECK(row("2110", "2200", 0, 4, 1)); // a new tile does not merge again
    CHECK(row("1110", "2100", 0, 4, 1)); // the pair nearest the wall merges
    CHECK(row("1110", "0012", 1, 4, 1));
    CHECK(row("1010", "2000", 0, 4, 1));
    CHECK(row("1210", "1210", 0, 0, 0));
    CHECK(row("0001", "0001", 1, 0, 0));
    CHECK(row("0101", "2000", 2, 4, 1)); // up
    CHECK(row("1100", "0002", 3, 4, 1)); // down
    CHECK(g2048_stuck((uint8_t[]){1, 2, 1, 2, 2, 1, 2, 1, 1, 2, 1, 2, 2, 1, 2, 1}));
    CHECK(!g2048_stuck((uint8_t[]){1, 2, 1, 2, 2, 1, 2, 1, 1, 2, 1, 2, 2, 1, 2, 2}));
    CHECK(!g2048_stuck((uint8_t[]){1, 2, 1, 2, 2, 1, 2, 1, 1, 2, 1, 2, 2, 1, 2, 0}));

    uint64_t now = 1000000;
    app_start(HOME, now);
    CHECK(app_draw(now) == 1);
    CHECK(app_draw(now) == 0); // nothing changed, nothing drawn
    shot(dir, "home");

    app_touch(DOWN, 400, 450, now), app_touch(UP, 400, 450, now);
    app_draw(now);
    shot(dir, "clock");
    app_touch(DOWN, 640, 400, now), app_touch(UP, 640, 400, now); // 24 hour
    fake.hour = 18, fake.min = 20, fake.sec = 12, fake.ms = 200;
    now += 5000000;
    app_draw(now);
    now += 5000000;
    fake.sec = 13;
    app_draw(now);
    shot(dir, "clock24");
    app_touch(DOWN, 60, 60, now), app_touch(UP, 60, 60, now); // home
    app_draw(now);
    app_touch(DOWN, 880, 450, now), app_touch(MOVE, 700, 100, now), app_touch(UP, 700, 100, now);
    app_draw(now);
    shot(dir, "home_evening"); // sliding off a card must not open it
    app_touch(DOWN, 880, 450, now), app_touch(UP, 880, 450, now);
    app_draw(now);

    // Play a whole game by swiping, and check the saved state adds up each move.
    struct { uint32_t magic, rng, score, best; uint8_t cells[16]; } g, old;
    CHECK(plat_load("2048", &g, sizeof g) && g.magic == 0x32303438);
    int moves = 0, mid = 0, partial_ok = 0;
    for (int i = 0; i < 20000; i++) {
        static const int dx[4] = {-100, 100, 0, 0}, dy[4] = {0, 0, -100, 100}, order[8] = {0, 3, 0, 3, 1, 3, 0, 2};
        int d = order[i & 7];
        old = g;
        app_touch(DOWN, 800, 400, now), app_touch(MOVE, 800 + dx[d], 400 + dy[d], now), app_touch(UP, 800 + dx[d], 400 + dy[d], now);
        plat_load("2048", &g, sizeof g);
        if (memcmp(&old, &g, sizeof g)) {
            unsigned a = 0, b = 0;
            for (int k = 0; k < 16; k++) a += old.cells[k] ? 1u << old.cells[k] : 0, b += g.cells[k] ? 1u << g.cells[k] : 0;
            CHECK(b - a == 2 || b - a == 4); // only the new tile adds value
            CHECK(g.score >= old.score && g.best >= g.score);
            moves++;
            if (moves == 60 && !mid) {
                mid = 1;
                app_draw(now + 50000);
                shot(dir, "2048_sliding");
                app_draw(now + 180000);
                app_draw(now + 400000);
                shot(dir, "2048");
                uint32_t *copy = malloc(W * H * 4);
                memcpy(copy, gfx_px, W * H * 4);
                app_start(G2048, now + 400000);
                app_draw(now + 400000);
                partial_ok = !memcmp(copy, gfx_px, W * H * 4);
            }
        }
        now += 400000;
        app_draw(now);
        if (g2048_stuck(g.cells)) break;
    }
    CHECK(g2048_stuck(g.cells));
    CHECK(partial_ok);
    app_draw(now += 400000);
    shot(dir, "2048_over");
    app_touch(DOWN, 200, 690, now), app_touch(UP, 200, 690, now);
    plat_load("2048", &g, sizeof g);
    CHECK(g.score == 0 && g.best >= old.score);
    printf("%d moves played, %d checks, %d failed\n", moves, checks, fails);
    return fails != 0;
}
