// Settings: how touches reach the screen, joining a Wi-Fi network, which apps are on the home screen, and the screensaver.
#include "app.h"
#include "gfx.h"
#include "hub.h"
#include "plat.h"

enum { MAX = 32, ROW_H = 68, LIST_Y = 376, LIST_H = H - LIST_Y - 28, SW_X = 1090, SW_Y = 166, LOOK_X = 980, LOOK_Y = 294 };
enum { NOTHING = -1, SWITCH = -2, LOOK = -3, TAB_WIFI = -4, TAB_APPS = -5, TAB_SAVER = -6, SHOW = -7, UPDATE = -8, CARD = 1000, SAVER = 2000, WAIT = 3000 }; // CARD + i: the switch of an app
enum { TAB_X = 740, TAB_Y = 28, TAB_W = 250, TAB_H = 76, APP_Y = 140, APP_W = 590, APP_H = 84, APP_STEP = 96 };
enum { WIFI, APP_LIST, SAVER_PAGE };
enum { SV_Y = 146, SV_W = 288, SV_H = 330, SV_STEP = 304, WAIT_Y = 584, WAIT_W = 190, WAIT_STEP = 206 };
enum { UP_Y = 684, UP_H = 92 }; // the banner for a newer version, at the bottom of every page
static const int waits[4] = {1, 5, 15, 30}; // minutes
static int page;
static Net nets[MAX];
static int count, scroll, held = NOTHING, drag_y, drag_scroll, moved;
static int top = H, bottom; // the strip to draw again: a whole screen takes 36 ms, a row 5
static const char *state;
static char mine[33]; // the network in use, or being tried
static int joined;
static uint64_t look_at, forget_until; // the network in use asks for a second tap

// Typing a password. It never leaves this file except to plat_join, and is wiped after.
enum { BOX_Y = 250, BOX_H = 76, SHOW_X = 1070 };
static char asking[33], pass[64];
static int len, shown, on_show;

static int same(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

int settings_secret(void) { return asking[0] != 0; }

static void stop_asking(void) {
    volatile char *p = pass;
    for (unsigned i = 0; i < sizeof pass; i++) p[i] = 0;
    asking[0] = 0, len = 0;
    app_redraw();
}

static void ask_for(const char *name) {
    stop_asking();
    __builtin_memcpy(asking, name, sizeof asking);
    shown = on_show = 0;
    keys_reset();
}

static void press(int code) {
    if (code == K_HIDE) return stop_asking();
    if (code == K_SEND) {
        if (len < 8) return;
        plat_join(asking, pass);
        look_at = 0;
        return stop_asking();
    }
    if (code == K_BACK && len) pass[--len] = 0;
    else if (code >= 32 && len < 63) pass[len++] = (char)code, pass[len] = 0;
    else return;
    redraw(0, BOX_Y - 60, W, BOX_H + 60);
    if (len == 8 || len == 7) redraw(1100, KB_Y + 270, 180, 90); // Join lights up
}

static void redo(int from, int to) {
    if (from < top) top = from;
    if (to > bottom) bottom = to;
}

static void redo_at(int what) {
    int y = LIST_Y + what * ROW_H - scroll;
    if (what <= TAB_WIFI || what >= SAVER) redo(what <= TAB_WIFI && what >= TAB_SAVER ? 0 : SV_Y, H);
    else if (what >= CARD) redo(APP_Y + (what - CARD) / 2 * APP_STEP, APP_Y + (what - CARD) / 2 * APP_STEP + APP_H);
    else if (what == SWITCH) redo(136, 252);
    else if (what == LOOK) redo(290, 362);
    else if (what >= 0) redo(y < LIST_Y ? LIST_Y : y, y + ROW_H);
}

static void open(uint64_t now) {
    stop_asking();
    forget_until = 0;
    held = NOTHING;
    scroll = moved = page = 0;
    state = plat_wifi(1);
    look_at = now + 300000;
    hub_check(now);
}

static int banner(void) { return hub_state() >= UP_READY; }
static int list_h(void) { return banner() ? UP_Y - 16 - LIST_Y : LIST_H; }
static int most(void) { return count * ROW_H > list_h() ? count * ROW_H - list_h() : 0; }

static int at(int x, int y) {
    if (hits(x, y, TAB_X - TAB_W, 0, 3 * TAB_W, 130)) return x < TAB_X ? TAB_SAVER : x < TAB_X + TAB_W ? TAB_WIFI : TAB_APPS;
    if (banner() && y >= UP_Y - 8) return (hub_state() == UP_READY || hub_state() == UP_FAILED) && hits(x, y, 980, UP_Y, 260, UP_H) ? UPDATE : NOTHING;
    if (page == SAVER_PAGE) {
        for (int i = 0; i < SAVERS; i++) if (hits(x, y, 40 + i * SV_STEP, SV_Y, SV_W, SV_H)) return SAVER + i;
        for (int i = 0; i < 4; i++) if (hits(x, y, 40 + i * WAIT_STEP, WAIT_Y, WAIT_W, 76)) return WAIT + i;
        return hits(x, y, 980, WAIT_Y, 260, 76) ? SHOW : NOTHING;
    }
    if (page) {
        const char *name;
        uint32_t color;
        int k = (y - APP_Y) / APP_STEP * 2 + (x >= W / 2);
        return y >= APP_Y && (y - APP_Y) % APP_STEP < APP_H && home_card(k, &name, &color) >= 0 ? CARD + k : NOTHING;
    }
    if (plat_smooth(-1) && hits(x, y, 40, 136, 1200, 116)) return SWITCH;
    if (state && hits(x, y, LOOK_X - 10, LOOK_Y - 10, 270, 84)) return LOOK;
    int i = (y - LIST_Y + scroll) / ROW_H;
    return hits(x, y, 40, LIST_Y, 1200, list_h()) && i < count ? i : NOTHING;
}

static void touch(int type, int x, int y, uint64_t now) {
    if (asking[0]) {
        int in = hits(x, y, SHOW_X - 10, BOX_Y - 10, 190, BOX_H + 20);
        if (type == DOWN && y >= KB_Y - 6) press(keys_down(x, y, now));
        else if (type == DOWN) on_show = in;
        if (type != UP) return;
        keys_up();
        if (on_show && in) shown = !shown, redraw(0, BOX_Y, W, BOX_H);
        on_show = 0;
        return;
    }
    if (type == DOWN) held = at(x, y), drag_y = y, drag_scroll = scroll, moved = 0, redo_at(held);
    if (type == MOVE && !page && drag_y >= LIST_Y && (moved || y - drag_y > 16 || drag_y - y > 16)) {
        moved = 1, held = NOTHING;
        scroll = drag_scroll + drag_y - y;
        if (scroll > most()) scroll = most();
        if (scroll < 0) scroll = 0;
        redo(LIST_Y, H);
    }
    if (type != UP) return;
    if (held != NOTHING && held == at(x, y)) {
        if (held <= TAB_WIFI && held >= TAB_SAVER) page = held == TAB_SAVER ? SAVER_PAGE : held == TAB_APPS;
        else if (held == SHOW) saver_show(now);
        else if (held == UPDATE) hub_update();
        else if (held >= WAIT) saver_minutes(waits[held - WAIT]);
        else if (held >= SAVER) saver_which(held - SAVER);
        else if (held >= CARD) {
            const char *name;
            uint32_t color;
            int app = home_card(held - CARD, &name, &color);
            if (app != CODE) app_set(app, !app_on(app)); // that one brings the updates
        } else if (held == SWITCH) plat_smooth(plat_smooth(-1) == 1);
        else if (held == LOOK) state = plat_wifi(2), look_at = now + 300000;
        else if (same(nets[held].name, mine) && joined) {
            if (now >= forget_until) forget_until = now + 3000000;
            else forget_until = 0, plat_join("", 0), look_at = 0;
        } else if (nets[held].kind == NET_LOCKED) ask_for(nets[held].name);
        else if (nets[held].kind == NET_OPEN) plat_join(nets[held].name, 0), look_at = 0;
    }
    redo_at(held);
    held = NOTHING, moved = 0;
}

static void bars(int x, int y, int signal, uint32_t c) {
    for (int i = 0; i < 4; i++) gfx_round(x + i * 11, y - 8 - i * 8, 8, 8 + i * 8, 3, c, signal > -84 + i * 10 ? 255 : 60);
}

static void padlock(int x, int y) {
    gfx_round(x + 3, y - 30, 18, 24, 9, 0xb9bfe0, 255);
    gfx_round(x + 7, y - 26, 10, 20, 5, 0x1b2130, 255);
    gfx_round(x, y - 18, 24, 18, 5, 0xb9bfe0, 255);
}

static int draw_asking(uint64_t now, int force) {
    if (keys_repeat(now)) press(K_BACK);
    if (!redraw_next(force)) return 0;
    gfx_gradient(0x161c2a, 0x0c1018);
    draw_home_button(255, 0);
    int x = gfx_text(F_DATE, 150, 88, LEFT, "Join ", 0xb9bfe0, 255);
    gfx_text(F_DATE, x + 14, 88, LEFT, asking, 0xffffff, 255);
    gfx_text(F_UI, 50, BOX_Y - 24, LEFT, len < 8 ? "Password, at least 8 characters" : "Password", 0xb9bfe0, 255);
    gfx_round(40, BOX_Y, SHOW_X - 60, BOX_H, 24, 0xffffff, 34);
    x = 70;
    if (shown) {
        const char *p = pass;
        while (*p && gfx_text_w(F_MONO, p) > SHOW_X - 150) p++;
        if (*p) x = gfx_text(F_MONO, x, BOX_Y + 48, LEFT, p, 0xffffff, 255);
    } else for (int i = len > 36 ? len - 36 : 0; i < len; i++, x += 26) gfx_round(x, BOX_Y + 30, 16, 16, 8, 0xffffff, 255);
    gfx_fill(x + 4, BOX_Y + 18, 3, 40, 0x8fa2ff, 255);
    gfx_round(SHOW_X, BOX_Y, 170, BOX_H, 24, 0xffffff, 34);
    gfx_text(F_UI, SHOW_X + 85, BOX_Y + 50, CENTER, shown ? "Hide" : "Show", 0xffffff, 255);
    keys_draw("Join", "Cancel", 0x3d5afe, 0x8fa2ff, len < 8);
    return 1;
}

static void toggle(int x, int y, int on) {
    gfx_round(x, y, 116, 60, 30, on ? 0x3ddc97 : 0x5a6478, 255);
    gfx_round(x + (on ? 60 : 4), y + 4, 52, 52, 26, 0xffffff, 255);
}

static void draw_top(void) {
    draw_home_button(255, 0);
    gfx_text(F_DATE, 150, 88, LEFT, "Settings", 0xffffff, 255);
    gfx_round(TAB_X - TAB_W, TAB_Y, 3 * TAB_W, TAB_H, 24, 0xffffff, 24);
    for (int i = -1; i < 2; i++) {
        int on = i == (page == SAVER_PAGE ? -1 : page);
        if (on || held == (i < 0 ? TAB_SAVER : TAB_WIFI - i)) gfx_round(TAB_X + i * TAB_W, TAB_Y, TAB_W, TAB_H, 24, on ? 0x3d5afe : 0xffffff, on ? 255 : 60);
        gfx_text(F_UI, TAB_X + i * TAB_W + TAB_W / 2, TAB_Y + 50, CENTER, i < 0 ? "Screensaver" : i ? "Apps" : "Wi-Fi", 0xffffff, 255);
    }
}

static void draw_update(void) {
    const char *title;
    int s = hub_state(), v = hub_newest(&title), n = 0;
    char line[90];
    for (const char *m = s == UP_READY ? "Update ready: version " : s == UP_FAILED ? "The update did not come. Version " : s == UP_COMING ? "Getting version " : "Starting version "; *m;) line[n++] = *m++;
    put_num(line + n, (unsigned)v, 1);
    gfx_round(40, UP_Y, 1200, UP_H, 28, s == UP_FAILED ? 0x7a3a2a : 0x1f7a5a, 255);
    gfx_text(F_UI, 74, UP_Y + 40, LEFT, line, 0xffffff, 255);
    for (n = 0; title[n] && n < 80; n++) line[n] = title[n], line[n + 1] = 0;
    if (!n) line[0] = 0;
    for (; n > 4 && gfx_text_w(F_UI, line) > 820; n--) line[n - 1] = 0, line[n - 2] = line[n - 3] = line[n - 4] = '.';
    gfx_text(F_UI, 74, UP_Y + 76, LEFT, line, 0xffffff, 190);
    if (s != UP_READY && s != UP_FAILED) return (void)gfx_text(F_UI, 1206, UP_Y + 56, RIGHT, "It restarts by itself", 0xffffff, 190);
    gfx_round(990, UP_Y + 12, 238, UP_H - 24, 22, 0xffffff, held == UPDATE ? 190 : 255);
    gfx_text(F_UI, 1109, UP_Y + 57, CENTER, s == UP_READY ? "Update" : "Try again", 0x14523c, 255);
}

static void draw_apps(void) {
    const char *name;
    uint32_t color;
    for (int i = 0, app; (app = home_card(i, &name, &color)) >= 0; i++) {
        int x = 40 + i % 2 * (APP_W + 20), y = APP_Y + i / 2 * APP_STEP, on = app_on(app);
        gfx_round(x, y, APP_W, APP_H, 24, 0xffffff, held == CARD + i && app != CODE ? 40 : 20);
        gfx_round(x + 20, y + 20, 44, 44, 14, color, on ? 255 : 90);
        gfx_text(F_UI, x + 90, y + 53, LEFT, name, 0xffffff, on ? 255 : 130);
        if (app == CODE) gfx_text(F_UI, x + APP_W - 22, y + 53, RIGHT, "Always on", 0xb9bfe0, 255);
        else toggle(x + APP_W - 136, y + 12, on);
    }
    if (banner()) return;
    char line[120], *p = line;
    for (const char *m = "Version "; *m;) *p++ = *m++;
    p = put_num(p, (unsigned)hub_version(), 1);
    for (const char *m = hub_state() == UP_CURRENT ? ", the newest. " : ". "; *m;) *p++ = *m++;
    for (const char *m = plat_kept(); *m && p < line + 118;) *p++ = *m++;
    *p = 0;
    gfx_text(F_UI, 50, 730, LEFT, "Off takes an app from the home screen. Updates do not bring it back.", 0xb9bfe0, 255);
    gfx_text(F_UI, 50, 772, LEFT, line, 0xb9bfe0, 255);
}

static void draw_saver(void) {
    static const char *const names[SAVERS] = {"Off", "Weather and time", "Today's headlines", "The full show"};
    int which = saver_which(-1);
    for (int i = 0; i < SAVERS; i++) {
        int x = 40 + i * SV_STEP, cx = x + SV_W / 2, l = gfx_left, t = gfx_top, r = gfx_right, b = gfx_bottom;
        gfx_round(x, SV_Y, SV_W, SV_H, 32, i == which ? 0x3d5afe : 0xffffff, i == which ? 255 : held == SAVER + i ? 60 : 24);
        gfx_round(x + 14, SV_Y + 14, SV_W - 28, 230, 22, i == 0 ? 0x05070d : i == 1 ? 0x235c93 : i == 2 ? 0x1b57a0 : 0x4a2a5e, 255);
        gfx_text(F_UI, cx, SV_Y + 298, CENTER, names[i], 0xffffff, 255);
        if (i == 0) gfx_text(F_UI, cx, SV_Y + 138, CENTER, "Stays as it is", 0xb9bfe0, 160);
        if (i == 1) {
            Clock c;
            plat_clock(&c);
            char s[12], *p = put_num(s, (c.hour + 11) % 12 + 1, 1);
            *p++ = ':', put_num(p, c.min, 2);
            gfx_text(F_TITLE, cx, SV_Y + 126, CENTER, s, 0xffffff, 255);
            weather_icon(cx, SV_Y + 188, 0.55f, 2, 1);
        }
        if (i == 3) {
            gfx_clip(l, t, r, b < SV_Y + 206 ? b : SV_Y + 206);
            news_anchor(4, cx - 55, SV_Y + 116, 0.45f, 4, 0, 0, 0), news_anchor(5, cx + 60, SV_Y + 116, 0.45f, 0, 0, 0, 0);
            gfx_clip(l, t, r, b);
            gfx_fill(x + 14, SV_Y + 198, SV_W - 28, 24, 0xd23b46, 255);
        }
        if (i == 2) { // the anchor behind the desk
            gfx_clip(l, t, r, b < SV_Y + 206 ? b : SV_Y + 206);
            news_anchor(0, cx, SV_Y + 106, 0.6f, 4, 0, 0, 0);
            gfx_clip(l, t, r, b);
            gfx_fill(x + 14, SV_Y + 198, SV_W - 28, 24, 0xd23b46, 255);
        }
    }
    int off = which == SAVER_OFF;
    gfx_text(F_UI, 50, WAIT_Y - 26, LEFT, "Starts when nobody has touched the screen for", 0xb9bfe0, off ? 100 : 255);
    for (int i = 0; i < 4; i++) {
        int x = 40 + i * WAIT_STEP, on = saver_minutes(0) == waits[i] && !off;
        char s[12], *p = put_num(s, (unsigned)waits[i], 1);
        for (const char *m = " min"; (*p++ = *m++);) {}
        gfx_round(x, WAIT_Y, WAIT_W, 76, 24, on ? 0x3d5afe : 0xffffff, on ? 255 : held == WAIT + i ? 80 : 24);
        gfx_text(F_UI, x + WAIT_W / 2, WAIT_Y + 50, CENTER, s, 0xffffff, off ? 100 : 255);
    }
    gfx_round(980, WAIT_Y, 260, 76, 24, 0xffffff, held == SHOW ? 90 : 34);
    gfx_text(F_UI, 1110, WAIT_Y + 50, CENTER, "Show it now", 0xffffff, off ? 100 : 255);
    if (banner()) return;
    gfx_text(F_UI, 50, 722, LEFT, "A touch brings back what was open. It does not start over the Clock app.", 0xb9bfe0, 255);
    gfx_text(F_UI, 50, 764, LEFT, "News: Google, BBC, NPR and Hacker News. No anchor from 10 PM to 6 AM.", 0xb9bfe0, 255);
}

static int draw(uint64_t now, int force) {
    if (asking[0]) return draw_asking(now, force);
    if (forget_until && now >= forget_until) forget_until = 0, redo(LIST_Y, H);
    static const char *said;
    static int up;
    if (up != hub_state()) {
        up = hub_state(), redo(0, H);
        if (scroll > most()) scroll = most();
    }
    if (page == APP_LIST && said != plat_kept()) said = plat_kept(), redo(740, H);
    if (now >= look_at && !page && held == NOTHING && !moved) { // the list holds still under a finger
        static Net fresh[MAX];
        look_at = now + 300000;
        __builtin_memset(fresh, 0, sizeof fresh);
        const char *s = plat_wifi(0);
        int n = s ? plat_nets(fresh, MAX) : 0, on = 0;
        const char *name = plat_network(&on);
        if (s != state || on != joined || !same(name, mine) || n != count || __builtin_memcmp(fresh, nets, sizeof nets)) {
            __builtin_memcpy(nets, fresh, sizeof nets);
            state = s, count = n, joined = on, redo(290, H);
            for (int i = 0; i < 32; i++) mine[i] = 0;
            for (int i = 0; i < 32 && name[i]; i++) mine[i] = name[i];
            if (scroll > most()) scroll = most();
        }
    }
    if (force) top = 0, bottom = H;
    if (top >= bottom) return 0;
    if (!force) gfx_clip(0, top, W, bottom > H ? H : bottom);
    top = H, bottom = 0;
    gfx_gradient(0x161c2a, 0x0c1018);
    if (page) {
        draw_top(), page == SAVER_PAGE ? draw_saver() : draw_apps();
        if (banner()) draw_update();
        return 1;
    }
    if (count) for (int i = scroll / ROW_H; i < count && i * ROW_H - scroll < list_h(); i++) {
        int y = LIST_Y + i * ROW_H - scroll, ours = same(nets[i].name, mine), kind = nets[i].kind;
        if (y + ROW_H <= gfx_top || y >= gfx_bottom) continue;
        gfx_round(40, y + 3, 1200, ROW_H - 6, 20, ours ? 0x3d5afe : 0xffffff, i == held ? 90 : ours ? 150 : 16);
        bars(70, y + 50, nets[i].signal, 0xffffff);
        gfx_text(F_UI, 140, y + 45, LEFT, nets[i].name, 0xffffff, kind == NET_OTHER ? 110 : 255);
        if (kind == NET_LOCKED) padlock(1182, y + 47);
        else if (!ours) gfx_text(F_UI, 1206, y + 45, RIGHT, kind == NET_OPEN ? "Open" : "Not supported", kind == NET_OPEN ? 0xf2b632 : 0xb9bfe0, 255);
        if (ours && joined) gfx_text(F_UI, 1150, y + 45, RIGHT, forget_until ? "Tap again to forget" : "Connected", 0xffffff, 255);
    }
    // What scrolled out of the list goes under the rest.
    if (gfx_top < LIST_Y) {
        int end = gfx_bottom;
        gfx_clip(gfx_left, gfx_top, gfx_right, end < LIST_Y ? end : LIST_Y);
        gfx_gradient(0x161c2a, 0x0c1018);
        gfx_clip(gfx_left, gfx_top, gfx_right, end);
    }
    if (banner()) { // and what is below it
        int l = gfx_left, t = gfx_top, r = gfx_right, b = gfx_bottom;
        gfx_clip(l, t > UP_Y - 16 ? t : UP_Y - 16, r, b);
        if (gfx_bottom > gfx_top) gfx_gradient(0x161c2a, 0x0c1018), draw_update();
        gfx_clip(l, t, r, b);
    }
    draw_top();
    int smooth = plat_smooth(-1);
    gfx_round(40, 136, 1200, 116, 28, 0xffffff, held == SWITCH ? 40 : 20);
    gfx_text(F_UI, 74, 184, LEFT, "Smooth picture", 0xffffff, smooth ? 255 : 120);
    // The line in os/kernel/kernel.c that this switch changes.
    gfx_text(F_MONO, 74, 228, LEFT, smooth ? "if ((!answer || smooth) && !first) wait_frame(smooth);" : "Not on this system", 0xb9bfe0, 255);
    if (smooth) toggle(SW_X, SW_Y, smooth == 2);
    gfx_text(F_DATE, 50, 344, LEFT, "Wi-Fi", 0xffffff, 255);
    gfx_text(F_UI, 220, 342, LEFT, state ? state : "Not on this system", 0xb9bfe0, 255);
    if (state) {
        gfx_round(LOOK_X, LOOK_Y, 260, 64, 24, 0xffffff, held == LOOK ? 90 : 34);
        gfx_text(F_UI, LOOK_X + 130, LOOK_Y + 44, CENTER, "Look again", 0xffffff, 255);
    }
    int max = most();
    if (max) {
        int bar = list_h() * list_h() / (count * ROW_H);
        gfx_round(1254, LIST_Y + (list_h() - bar) * scroll / max, 6, bar, 3, 0xffffff, 90);
    }
    return 1;
}

const App settings_app = {open, touch, draw};
