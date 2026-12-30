// PC build: tests the 2048 rules and the touch paths, and saves pictures of each
// screen, using the same app code as the frame.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/app.h"
#include "../core/crypto.h"
#include "../core/gfx.h"
#include "../core/plat.h"

static Clock fake = {2026, 11, 28, 1, 14, 8, 37, 900};
static struct { char name[16]; char data[512]; int len; } files[16];
static int fails, checks;
void check(int ok, int line, const char *what) {
    checks++;
    if (!ok) fails++, printf("FAILED web_test line %d: %s\n", line, what);
}
void test_web(const char *dir, uint64_t now);
void test_hub(const char *dir, uint64_t now);
void test_hue(const char *dir, uint64_t now);
void test_weather(const char *dir, uint64_t now);
void test_news(const char *dir, uint64_t now);
void test_show(const char *dir, uint64_t now);

void plat_clock(Clock *c) { *c = fake; }
Clock *host_clock(void) { return &fake; }
void plat_log(const char *s) { puts(s); }
int plat_load(const char *name, void *buf, int len) {
    for (int i = 0; i < 16; i++)
        if (!strcmp(files[i].name, name) && files[i].len == len) return memcpy(buf, files[i].data, len), 1;
    return 0;
}
void plat_save(const char *name, const void *buf, int len) {
    int i = 0;
    while (files[i].name[0] && strcmp(files[i].name, name)) i++;
    strcpy(files[i].name, name);
    memcpy(files[i].data, buf, files[i].len = len);
}

int ran;
const char *plat_run(const void *system, int n) { return ran = n, *(const char *)system == 'K' ? 0 : "It is damaged."; }
uint32_t host_utc = 1798000000;
uint32_t plat_utc(void) { return host_utc; }
int host_zone;
void plat_zone(int ahead) { host_zone = ahead; }
void plat_random(void *out, int n) { while (n--) ((char *)out)[n] = (char)rand(); }

static int link_up;
static char sent[600];
const char *plat_kept(void) { return "This version is stored."; }
static int smooth, looks, net_count;
static Net nets[20];
int plat_smooth(int on) { return 1 + (on < 0 ? smooth : (smooth = on)); }
const char *plat_wifi(int look) { return looks += !!look, "Pick your network"; }
static char net[33], net_pass[64];
static int net_on;
const char *plat_network(int *joined) { return *joined = net_on, net; }
void plat_join(const char *name, const char *password) { strcpy(net, name), strcpy(net_pass, password ? password : ""), net_on = 0; }
int plat_nets(Net *out, int max) { return memcpy(out, nets, sizeof *nets * (net_count < max ? net_count : max)), net_count; }
int plat_link(void) { return link_up; }
int plat_send(const char *line) {
    if (link_up) snprintf(sent, sizeof sent, "%s", line);
    return link_up;
}
void plat_stats(Stats *s) {
    static int n;
    n++;
    *s = (Stats){{20 + n * 7 % 60, 10 + n % 50, 90, 0, -1}, 1020000, 400000 + n * 3000, 9400, 5000, 3300, 1008, 9000 + n, 21};
}

#define CHECK(x) (checks++, (x) ? 0 : (fails++, printf("FAILED line %d: %s\n", __LINE__, #x)))

#include "net_test.h"

#define TAP(x, y) (app_touch(DOWN, x, y, now), app_touch(UP, x, y, now))

void shot(const char *dir, const char *name);
void shot_of(const char *dir, const char *name) { shot(dir, name); }
void shot(const char *dir, const char *name) {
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

    // The maths behind Wi-Fi passwords, against published answers: RFC 2202, IEEE 802.11 annex J, RFC 3394.
    uint8_t made[40], aes_key[16], data[16];
    Hmac h;
    Pass pw;
    hmac_key(&h, "Jefe", 4);
    hmac_sha1(&h, "what do ya want for nothing?", 28, made);
    CHECK(!memcmp(made, "\xef\xfc\xdf\x6a\xe5\xeb\x2f\xa2\xd2\x74\x16\xd5\xf1\x84\xdf\x9c\x25\x9a\x7c\x79", 20));
    pass_begin(&pw, "password", "IEEE");
    while (!pass_step(&pw, 100)) {}
    CHECK(!memcmp(pw.out, "\xf4\x2c\x6f\xc5\x2d\xf0\xeb\xef\x9e\xbb\x4b\x90\xb3\x8a\x5f\x90"
                          "\x2e\x83\xfe\x1b\x13\x5a\x70\xe2\x3a\xed\x76\x2e\x97\x10\xa1\x2e", 32));
    for (int i = 0; i < 16; i++) aes_key[i] = (uint8_t)i, data[i] = (uint8_t)(i * 17);
    aes_wrap(aes_key, data, 16, made);
    CHECK(!memcmp(made, "\x1f\xa6\x8b\x0a\x81\x12\xb4\x47\xae\xf3\x4b\xd8\xfb\x5a\x7b\x82\x9d\x3e\x86\x23\x71\xd2\xcf\xe5", 24));
    CHECK(aes_unwrap(aes_key, made, 24, made) && !memcmp(made, data, 16));

    test_net();
    uint64_t now = 1000000;
    saver_which(SAVER_OFF); // hours pass in here without a touch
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
    app_touch(DOWN, 1000, 450, now), app_touch(MOVE, 1000, 100, now), app_touch(UP, 1000, 100, now);
    app_draw(now);
    shot(dir, "home_evening"); // sliding off a card must not open it
    app_touch(DOWN, 1000, 450, now), app_touch(UP, 1000, 450, now);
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

    // Every card opens its own app, and the corner always leads home.
    static const int cx[5] = {487, 792, 1097, 182, 487}, cy[5] = {350, 350, 350, 640, 640};
    static const char *const names[5] = {"card_clock", "card_weather", "card_2048", "card_system", "card_code"};
    uint32_t *pic[6];
    app_start(HOME, now);
    app_draw(now);
    for (int i = 0; i < 6; i++) {
        if (i < 5) TAP(cx[i], cy[i]);
        app_draw(now);
        memcpy(pic[i] = malloc(W * H * 4), gfx_px, W * H * 4);
        if (i < 5) shot(dir, names[i]);
        for (int k = 0; k < i; k++) CHECK(memcmp(pic[i], pic[k], W * H * 4));
        if (i < 5) TAP(60, 60);
        app_draw(now);
    }

    // Snake: its card opens it, a swipe starts it, it ends at the wall, and the best score is kept.
    app_start(HOME, now);
    app_draw(now);
    shot(dir, "home_snake");
    TAP(792, 640);
    app_draw(now);
    CHECK(app_current() == SNAKE);
    shot(dir, "snake_ready");
    app_touch(DOWN, 800, 400, now), app_touch(MOVE, 700, 400, now), app_touch(UP, 700, 400, now); // left: into itself, ignored
    app_draw(now += 1000000);
    CHECK(!snake_over());
    app_touch(DOWN, 800, 400, now), app_touch(MOVE, 900, 400, now), app_touch(UP, 900, 400, now); // right: starts
    for (int i = 0; i < 6; i++) app_draw(now += 160000);
    app_touch(DOWN, 800, 400, now), app_touch(MOVE, 800, 500, now), app_touch(UP, 800, 500, now); // down
    for (int i = 0; i < 3; i++) app_draw(now += 160000);
    app_touch(DOWN, 800, 400, now), app_touch(MOVE, 700, 400, now), app_touch(UP, 700, 400, now); // left
    for (int i = 0; i < 2; i++) app_draw(now += 160000);
    app_touch(DOWN, 800, 400, now), app_touch(MOVE, 800, 300, now), app_touch(UP, 800, 300, now); // up: into the neck? it is going left, so fine
    app_draw(now += 160000);
    shot(dir, "snake_playing");
    CHECK(!snake_over());
    for (int i = 0; i < 40 && !snake_over(); i++) app_draw(now += 160000); // straight up into the wall
    CHECK(snake_over());
    app_draw(now += 160000);
    shot(dir, "snake_over");
    TAP(200, 690); // new game
    app_draw(now);
    CHECK(!snake_over());
    app_start(HOME, now);
    app_draw(now);

    // Draw: a swipe, even within one card, leads to its card on the second page. Lines stay on the paper.
    app_touch(DOWN, 440, 450, now), app_touch(MOVE, 370, 450, now), app_touch(MOVE, 360, 450, now), app_touch(UP, 360, 450, now);
    app_draw(now);
    CHECK(app_current() == CLOCK); // too short for a swipe
    TAP(60, 60);
    app_draw(now);
    app_touch(DOWN, 600, 450, now), app_touch(MOVE, 500, 450, now), app_touch(MOVE, 400, 450, now), app_touch(UP, 400, 450, now);
    app_draw(now);
    CHECK(app_current() == HOME);
    shot(dir, "home_second");
    TAP(182, 350);
    app_draw(now);
    CHECK(app_current() == DRAW);
#define DOT(x, y) (gfx_px[(W - 1 - (x)) * H + (y)] & 0xffffff)
#define STROKE(x0, y0, x1, y1) (app_touch(DOWN, x0, y0, now), app_touch(MOVE, x1, y1, now), app_touch(UP, -1, -1, now)) // as a long hold ends
    CHECK(DOT(700, 400) == 0xffffff && DOT(W - 1, H - 1) == 0xffffff);
    app_touch(DOWN, 300, 200, now);
    CHECK(app_draw(now) == 1 && gfx_right - gfx_left < 30 && gfx_bottom - gfx_top < 30 && DOT(300, 200) == 0x15171c); // a dot, at once
    app_touch(MOVE, 500, 200, now), app_touch(MOVE, 500, 300, now); // two before the next picture
    CHECK(gfx_right - gfx_left < 30); // nor may they move the limits of the one being copied
    app_touch(UP, 500, 300, now);
    CHECK(app_draw(now) == 1 && DOT(400, 200) == 0x15171c && DOT(500, 250) == 0x15171c && app_draw(now) == 0);
    for (int i = 0; i < 8; i++) { // every color, and each width
        TAP(50 + i % 2 * 76, 180 + i / 2 * 76);
        TAP(34 + i % 3 * 54, 497);
        app_touch(DOWN, 620 + i * 80, 120, now);
        for (int k = 1; k < 60; k++) app_touch(MOVE, 620 + i * 80 + (k / 10 % 2 ? 10 - k % 10 : k % 10) * 3, 120 + k * 5, now);
        app_touch(UP, 640, 420, now);
        app_draw(now);
        for (int k = 0; k < i; k++) CHECK(DOT(620 + i * 80, 120) != DOT(620 + k * 80, 120));
    }
    TAP(34 + 2 * 54, 497);
    STROKE(600, 600, 0, 600);     // into the buttons, but not over them
    STROKE(90, 300, 700, 700);    // from the buttons: not a line
    STROKE(1200, 700, 1279, 799); // the corner
    app_draw(now);
    CHECK(DOT(180, 600) != 0xffffff && DOT(600, 640) == 0xffffff && DOT(1279, 799) != 0xffffff);
    uint32_t *drawn = malloc(W * H * 4);
    memcpy(drawn, gfx_px, W * H * 4);
    app_redraw(), app_draw(now);
    CHECK(!memcmp(drawn, gfx_px, W * H * 4));
    shot(dir, "draw");
    TAP(60, 60);
    app_draw(now);
    CHECK(app_current() == HOME);
    TAP(182, 350); // home is still on the second page, and the drawing still there
    app_draw(now);
    CHECK(app_current() == DRAW && !memcmp(drawn, gfx_px, W * H * 4));
    free(drawn);
    TAP(88, 600);
    STROKE(380, 100, 380, 300); // the eraser, through the first line
    app_draw(now);
    CHECK(DOT(380, 200) == 0xffffff && DOT(480, 200) == 0x15171c);
    TAP(88, 700);
    app_draw(now);
    shot(dir, "draw_sure");
    CHECK(DOT(480, 200) == 0x15171c); // one tap does not clear it
    CHECK(app_draw(now += 3100000) == 1 && app_draw(now) == 0);
    TAP(88, 700);
    app_draw(now);
    CHECK(DOT(480, 200) == 0x15171c); // nor does a late second one
    TAP(88, 700);
    app_draw(now);
    int inked = 0;
    for (int x = 176; x < W; x++) for (int y = 0; y < H; y++) inked += DOT(x, y) != 0xffffff;
    CHECK(!inked);
    app_start(HOME, now);
    app_draw(now);
    app_touch(DOWN, 300, 600, now), app_touch(MOVE, 700, 600, now), app_touch(UP, 700, 600, now); // back to the first page
    app_draw(now);

    test_web(dir, now);
    test_hub(dir, now);
    net_on = 1, test_hue(dir, now), net_on = 0;

    // Weather: a damaged line must not replace good data.
    link_up = 1;
    app_start(WEATHER, now);
    char wx[900], *p = wx + sprintf(wx, "WX 1798496100 70 64 24 6 2 1");
    static const int codes[12] = {2, 1, 0, 0, 3, 45, 51, 61, 71, 80, 95, 0};
    for (int i = 0; i < 12; i++) p += sprintf(p, " %d %d %d %d", (14 + i) % 24, 70 - i * 7, codes[i], i < 4);
    for (int i = 0; i < 6; i++) p += sprintf(p, " %d %d %d %d 10", (1 + i) % 7, 72 - i, 51 - i * 11, codes[i * 2]);
    strcpy(p, " Los Angeles");
    app_line(wx);
    CHECK(app_draw(now) == 1);
    shot(dir, "weather");
    app_line("WX 1 2 3");
    app_line("WX");
    CHECK(app_draw(now) == 0);
    TAP(400, 300); // Celsius
    CHECK(app_draw(now) == 1);
    shot(dir, "weather_c");
    app_line(wx); // new weather keeps the chosen unit
    app_draw(now);
    memcpy(pic[0], gfx_px, W * H * 4);
    TAP(400, 300);
    app_draw(now);
    CHECK(memcmp(pic[0], gfx_px, W * H * 4));

    net_on = 1, test_weather(dir, now), test_news(dir, now), net_on = looks = 0; test_show(dir, now);
    app_start(MONITOR, now);
    for (int i = 0; i < 90; i++) app_draw(now += 500000);
    CHECK(app_draw(now + 1000) == 0);
    shot(dir, "system");

    // Code: type with the keyboard, send, read the reply, stop, start over.
    app_start(CODE, now);
    app_draw(now);
    shot(dir, "code");
    TAP(600, 740); // text box
    app_draw(now);
    TAP(704, 485), TAP(192 + 64, 575); // y, s
    TAP(620, 755), TAP(90, 665), TAP(64, 485); // space, shift, Q
    app_draw(now);
    shot(dir, "code_keys");
    TAP(1180, 755);
    CHECK(!strcmp(sent, "ASK ys Q"));
    TAP(600, 740), TAP(64, 485), TAP(1180, 755); // busy: must not send
    CHECK(!strcmp(sent, "ASK ys Q"));
    TAP(1035, 755);
    app_line("AB Writing");
    app_line("AK Write game.html");
    char big[2100] = "AT ";
    memset(big + 3, 'x', 2000);
    app_line(big);
    app_line("AT I made game.html, a small page where you catch falling stars. Open it in a browser on your PC to play, and tell me what to change.");
    app_line("AT");
    app_draw(now);
    shot(dir, "code_reply");
    TAP(1160, 60);
    CHECK(!strcmp(sent, "STOP"));
    app_line("AE Stopped.");
    app_line("AI Ready");
    for (int i = 0; i < 900; i++) app_line("AT line"); // more than it can hold
    app_touch(DOWN, 600, 300, now), app_touch(MOVE, 600, 30000, now), app_touch(UP, 600, 30000, now);
    app_draw(now);
    app_touch(DOWN, 600, 300, now), app_touch(MOVE, 600, -30000, now), app_touch(UP, 600, -30000, now);
    app_draw(now);
    TAP(1160, 60);
    CHECK(!strcmp(sent, "NEW"));
    TAP(600, 740);
    for (int i = 0; i < 600; i++) TAP(64, 485); // longer than the box allows
    sent[0] = 0;
    TAP(1180, 755);
    CHECK(strlen(sent) > 300 && strlen(sent) < 500);
    link_up = 0;
    app_draw(now);
    shot(dir, "code_lost");

    // Settings: the switch, the list, picking one, and dragging without picking.
    app_start(HOME, now);
    app_draw(now);
    TAP(1190, 120);
    app_draw(now);
    CHECK(app_current() == SETTINGS && looks == 1);
    net_count = 14;
    for (int i = 0; i < 14; i++) sprintf(nets[i].name, "Network %d", i + 1), nets[i].signal = -40 - i * 4, nets[i].kind = i == 2 ? NET_OPEN : i == 3 ? NET_OTHER : NET_LOCKED;
    CHECK(app_draw(now += 400000) == 1 && app_draw(now += 400000) == 0);
    TAP(1150, 190);
    CHECK(smooth == 1 && app_draw(now) == 1);
#define ALL_PARTS while (app_draw(now)) gfx_clip(0, 0, W, H)
    TAP(500, 376 + 68 * 3 + 30); // a kind we cannot join
    ALL_PARTS;
    CHECK(!app_secret() && !net[0]);
    TAP(500, 376 + 68 + 30);
    ALL_PARTS;
    CHECK(app_secret());
    static uint32_t was[W * H];
    // Every key: what it types, and that drawing only the changed parts matches drawing everything.
    // f R(shift) 7(123) [(page 2) delete delete ... then a password of 9
    static const int kx[] = {64 + 3 * 128 + 60, 90, 3 * 128 + 60, 80, 6 * 128 + 60, 90, 60, 1180, 80, 90, 64, 1180, 1180, 1180, 1180, 1180};
    static const int ky[] = {575, 665, 485, 755, 485, 665, 485, 665, 755, 665, 485, 665, 665, 665, 665, 665};
    for (int i = 0; i < 16; i++) {
        app_touch(DOWN, kx[i], ky[i], now);
        CHECK(app_draw(now) == 1);
        ALL_PARTS;
        memcpy(was, gfx_px, sizeof was);
        app_redraw(), app_draw(now);
        CHECK(!memcmp(was, gfx_px, sizeof was));
        app_touch(UP, kx[i], ky[i], now);
        ALL_PARTS;
        memcpy(was, gfx_px, sizeof was);
        app_redraw(), app_draw(now);
        CHECK(!memcmp(was, gfx_px, sizeof was));
        if (i == 9) shot(dir, "password_keys");
    }
    for (int i = 0; i < 7; i++) TAP(64 + 128 * i, 485);
    TAP(1180, 755); // 7 is too short
    CHECK(app_secret() && !net[0]);
    TAP(64, 665), TAP(320, 665), TAP(80, 755), TAP(64 + 128, 485); // Z shifted, then a digit
    ALL_PARTS;
    shot(dir, "password");
    TAP(1150, 290);
    ALL_PARTS;
    shot(dir, "password_shown");
    TAP(1180, 755);
    CHECK(!strcmp(net, "Network 2") && !strcmp(net_pass, "qwertyuX2") && !app_secret());
    ALL_PARTS;
    CHECK(app_draw(now += 400000) == 0);
    net_on = 1;
    CHECK(app_draw(now += 400000) == 1);
    shot(dir, "settings");
    TAP(500, 376 + 68 + 30); // one tap must not forget it
    ALL_PARTS;
    CHECK(net[0]);
    now += 3500000;
    ALL_PARTS;
    TAP(500, 376 + 68 + 30);
    CHECK(net[0]);
    TAP(500, 376 + 68 + 30);
    CHECK(!net[0]);
    ALL_PARTS;
    now += 400000;
    ALL_PARTS;
    TAP(500, 376 + 68 * 2 + 30);
    CHECK(!strcmp(net, "Network 3") && !net_pass[0]);
    now += 400000;
    ALL_PARTS;
    app_touch(DOWN, 500, 700, now), app_touch(MOVE, 500, -900, now), app_touch(UP, 500, -900, now);
    ALL_PARTS;
    shot(dir, "settings_end");
    for (int i = 0; i < 6; i++) {
        static const int xs[6] = {500, 500, 1150, 1100, 60, 1150}, ys[6] = {600, 390, 190, 326, 740, 190};
        app_touch(DOWN, xs[i], ys[i], now);
        CHECK(app_draw(now) == 1 && gfx_bottom - gfx_top < H);
        memcpy(was, gfx_px, sizeof was);
        app_redraw(), app_draw(now);
        CHECK(!memcmp(was, gfx_px, sizeof was));
        app_touch(UP, xs[i], ys[i], now);
        ALL_PARTS;
        if (app_secret()) TAP(1030, 755);
        CHECK(!app_secret());
        ALL_PARTS;
    }
    app_touch(DOWN, 500, 400, now), app_touch(MOVE, 500, 9000, now), app_touch(UP, 500, 9000, now);
    TAP(1100, 326);
    CHECK(looks == 3);
    TAP(1150, 190);
    CHECK(smooth == 0);
    net_count = 0; // all gone while looking at the end of the list
    CHECK(app_draw(now += 400000) == 1);
    TAP(500, 750);

    // Settings, Apps: off takes the card away, by name, and on brings it back.
    TAP(1130, 66);
    CHECK(app_draw(now) == 1);
    shot(dir, "settings_apps");
    TAP(500, 180); // Web
    ALL_PARTS;
    TAP(1100, 180); // Clock
    CHECK(app_draw(now) == 1);
    memcpy(was, gfx_px, sizeof was);
    app_redraw(), app_draw(now);
    CHECK(!memcmp(was, gfx_px, sizeof was));
    shot(dir, "settings_apps_off");
    CHECK(!app_on(WEB) && !app_on(CLOCK) && app_on(WEATHER) && app_on(CODE));
    char kept[192];
    CHECK(plat_load("apps off", kept, sizeof kept) && !strcmp(kept, "web") && !strcmp(kept + 12, "clock"));
    app_start(HOME, now);
    app_draw(now);
    shot(dir, "home_fewer");
    TAP(182, 350);
    app_draw(now);
    CHECK(app_current() == WEATHER); // the first card now
    app_start(SETTINGS, now);
    app_draw(now);
    TAP(1130, 66);
    app_draw(now);
    for (int i = 0, a; i < 16; i++) { // Code has no switch: without it there are no updates
        const char *name;
        uint32_t color;
        if ((a = home_card(i, &name, &color)) < 0) break;
        TAP(i % 2 ? 1100 : 500, 180 + i / 2 * 96);
        CHECK(app_on(a) == (a == WEB || a == CLOCK || a == CODE));
        TAP(i % 2 ? 1100 : 500, 180 + i / 2 * 96);
        TAP(i % 2 ? 1100 : 500, 180 + i / 2 * 96);
        if (a != CODE) app_set(a, 1);
        CHECK(app_on(a));
    }
    app_draw(now);

    // Turning the frame: only after half a second, never from lying flat.
    app_start(CLOCK, now);
    app_draw(now);
    CHECK(app_tilt(900, now) == 0 && app_tilt(-900, now) == 0 && app_tilt(-900, now + 400000) == 0);
    CHECK(app_tilt(900, now + 450000) == 0 && app_tilt(-900, now + 500000) == 0); // a bump starts it over
    CHECK(app_tilt(-900, now + 900000) == 0 && app_tilt(-900, now + 1000000) == 1);
    CHECK(app_draw(now) == 1); // everything is redrawn
    CHECK(app_turned() == 1);
    CHECK(app_tilt(0, now + 2000000) == 1 && app_tilt(200, now + 9000000) == 1);
    CHECK(app_tilt(600, now + 9100000) == 1 && app_tilt(600, now + 9700000) == 0 && app_turned() == 0);
    // Flipped copy: each point lands diagonally opposite, and a partial copy leaves the rest alone.
    uint32_t *scr = malloc(W * H * 4), *part = malloc(W * H * 4);
    gfx_left = 0;
    gfx_copy(scr, 1);
    int bad = 0;
    for (int i = 0; i < W * H; i++) bad += scr[i] != (gfx_px[W * H - 1 - i] | 0xff000000);
    CHECK(!bad);
    memset(part, 0, W * H * 4);
    gfx_left = 500;
    gfx_copy(part, 1);
    for (int i = 0; i < W * H; i++) bad += part[i] != (i < 500 * H ? 0 : scr[i]);
    CHECK(!bad);
    memset(part, 0, W * H * 4);
    gfx_copy(part, 0);
    for (int i = 0; i < W * H; i++) bad += part[i] != (i < (W - 500) * H ? gfx_px[i] | 0xff000000 : 0);
    CHECK(!bad);
    // A pressed card is redrawn by itself. It must match a full redraw, and touch nothing else.
    gfx_clip(0, 0, W, H);
    app_start(HOME, now);
    app_draw(now);
    memcpy(scr, gfx_px, W * H * 4);
    app_touch(DOWN, 600, 300, now);
    CHECK(app_draw(now) == 1 && gfx_right - gfx_left == 285 && gfx_bottom - gfx_top == 268);
    int same = 0;
    for (int i = 0; i < W * H; i++) {
        int x = W - 1 - i / H, y = i % H;
        if (hits(x, y, gfx_left, gfx_top, gfx_right - gfx_left, gfx_bottom - gfx_top)) same += gfx_px[i] == scr[i];
        else bad += gfx_px[i] != scr[i];
    }
    CHECK(!bad && same < 285 * 268 / 2);
    memcpy(part, gfx_px, W * H * 4);
    app_redraw();
    app_draw(now);
    CHECK(!memcmp(part, gfx_px, W * H * 4));
    app_touch(MOVE, 5, 700, now);
    CHECK(app_draw(now) == 1 && !memcmp(scr, gfx_px, W * H * 4) && app_draw(now) == 0);
    app_start(CLOCK, now);
    app_draw(now);
    app_touch(DOWN, 60, 60, now);
    CHECK(app_draw(now) == 1 && gfx_right == 136 && app_draw(now) == 1 && gfx_right == W);
    app_touch(UP, 600, 600, now);
    app_draw(now);
    gfx_clip(0, 0, W, H);
    printf("%d moves played, %d checks, %d failed\n", moves, checks, fails);
    return fails != 0;
}
