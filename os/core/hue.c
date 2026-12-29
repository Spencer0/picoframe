// Lights: rooms and lights on a Philips Hue Bridge, over the Wi-Fi of the house. The bridge is found by
// asking the network for one (net.c, names that end in .local) and lets us in after a press on its button.
#include "app.h"
#include "gfx.h"
#include "http.h"
#include "json.h"
#include "plat.h"

#define BRIDGE "http://_hue._tcp.local/api"
enum { X0 = 40, Y0 = 150, TW = 386, TH = 112, DX = 407, DY = 128, PAGE = 15, TAB_X = 740, TAB_W = 250, ALL_X = 440, ALL_W = 260, BAR_Y = 28, BAR_H = 76 };
enum { NOTHING = -1, ALL = -2, TAB = -3 }; // TAB: rooms, TAB - 1: lights
enum { IDLE, PAIRING, READING, SETTING };
enum { MOST = 64, REST = 3000000, SOON = 700000 };
typedef struct { int id; char name[30]; char on, some, there; } Thing; // some: a room with only a few on

static struct { char key[64]; } us;
static Thing things[2][MOST]; // rooms and lights
static int count[2], tab, page, held = NOTHING, from_x;
static int doing, request, reading, loaded, have, failures, met, watching;
static uint64_t next_at, asked_at, tapped_at;
static struct { int light, id, on, tries; } wants[8]; // what was tapped and not yet sent
static int nwants;
static const char *trouble = "";

static char *add(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return *p = 0, p;
}

static void send(int what, const char *method, const char *path, const char *say, uint64_t now) {
    static char address[200], body[60];
    add(add(add(add(address, BRIDGE), us.key[0] ? "/" : ""), us.key), path);
    int n = (int)(add(body, say) - body);
    doing = what, asked_at = now;
    request = http_ask(method, address, 0, 0, body, n);
}

static int refused(const char *s) { // the kind of error in the answer, or 0
    s = json_blank(s);
    if (*s != '[') return 0;
    const char *e = json_member(s + 1, "error");
    return e ? (int)json_number(json_member(e, "type")) : 0;
}

static int yes(const char *object, const char *name) {
    const char *v = object ? json_member(object, name) : 0;
    return v && *v == 't';
}

static int read_things(int lights, const char *s) { // 1 if anything is different now
    static Thing fresh[MOST];
    const char *id, *v;
    int n = 0;
    __builtin_memset(fresh, 0, sizeof fresh);
    s = json_blank(s);
    if (*s++ != '{') return 0;
    while (n < MOST && json_pair(&s, &id, &v)) {
        Thing *t = &fresh[n];
        const char *state = json_member(v, "state"), *type = json_member(v, "type");
        char kind[8] = "";
        if (type) json_text(type, kind, sizeof kind);
        if (!lights && kind[0] != 'R' && kind[0] != 'Z') continue; // rooms and zones, not what apps made for themselves
        t->id = (int)json_number(id);
        json_text(json_member(v, "name"), t->name, sizeof t->name);
        t->on = (char)yes(state, lights ? "on" : "any_on");
        t->some = (char)(!lights && t->on && !yes(state, "all_on"));
        t->there = (char)(!lights || yes(state, "reachable"));
        n++;
    }
    int same = n == count[lights] && !__builtin_memcmp(fresh, things[lights], sizeof fresh);
    count[lights] = n;
    __builtin_memcpy(things[lights], fresh, sizeof fresh);
    if (lights == tab && page * PAGE >= n) page = 0;
    return !same;
}

static void say(const char *s) {
    if (s != trouble) trouble = s, redraw_all();
}

static void forget(void) {
    us.key[0] = 0, have = met = count[0] = count[1] = nwants = 0;
    plat_save("hue", &us, sizeof us);
    redraw_all();
}

static void answered(uint64_t now) {
    int s = http_state(request), was = doing;
    if (s == HTTP_BUSY) return;
    doing = IDLE, next_at = now + REST;
    int bad = s != HTTP_DONE || http_status != 200, kind = bad ? 0 : refused(http_body);
    if (was == SETTING) {
        if (bad && wants[0].tries++ < 2) { next_at = now + 300000; return; }
        for (int i = 1; i < nwants; i++) wants[i - 1] = wants[i];
        nwants--, tapped_at = now, next_at = now + SOON; // then look what became of it
    }
    if (bad) {
        if (++failures > 1) say(have ? "The Hue Bridge does not answer." : "No Hue Bridge found on this network yet.");
        return;
    }
    failures = 0, say("");
    if (was == PAIRING) {
        const char *b = json_blank(http_body), *done = *b == '[' ? json_member(b + 1, "success") : 0;
        if (!met) met = 1, redraw_all();
        next_at = now + 1000000;
        if (!done || !json_text(json_member(done, "username"), us.key, sizeof us.key)) return;
        for (const char *k = us.key; *k; k++)
            if (!((*k >= '0' && *k <= '9') || ((*k | 32) >= 'a' && (*k | 32) <= 'z') || *k == '-')) { us.key[0] = 0; return; }
        plat_save("hue", &us, sizeof us);
        plat_log("hue: the bridge let us in");
        next_at = now, reading = 0, redraw_all();
    } else if (kind == 1) forget(); // it does not know us any more
    else if (was == READING) {
        if (tapped_at >= asked_at || nwants) { next_at = now + SOON, reading = 0; return; } // from before the last tap
        if (read_things(reading, http_body)) redraw_all();
        if (!reading) reading = 1, next_at = now;
        else {
            reading = 0;
            if (!have) have = 1, redraw_all();
        }
    }
}

void hue_poll(uint64_t now, int watched) {
    int joined;
    watching = watched;
    if (doing) return answered(now);
    if (nwants && now >= next_at && (watched || http_idle())) {
        char path[40], *p = put_num(add(path, wants[0].light ? "/lights/" : "/groups/"), (unsigned)wants[0].id, 1);
        add(p, wants[0].light ? "/state" : "/action");
        return send(SETTING, "PUT", path, wants[0].on ? "{\"on\":true}" : "{\"on\":false}", now);
    }
    if (!watched || now < next_at) return;
    plat_network(&joined);
    if (!joined) {
        next_at = now + 500000;
        return say("The frame is not on Wi-Fi. Pick a network in Settings.");
    }
    if (!us.key[0]) send(PAIRING, "POST", "", "{\"devicetype\":\"picoframe#frame\"}", now);
    else send(READING, "GET", reading ? "/lights" : "/groups", "", now);
}

static void want(int light, int id, int on, uint64_t now) {
    int i = doing == SETTING; // the first one is on its way already
    while (i < nwants && !(wants[i].light == light && wants[i].id == id)) i++;
    if (i == 8) return;
    if (i == nwants) nwants++;
    wants[i].light = light, wants[i].id = id, wants[i].on = on, wants[i].tries = 0;
    tapped_at = now, next_at = doing ? next_at : now;
}

static void open(uint64_t now) {
    if (!loaded) loaded = 1, plat_load("hue", &us, sizeof us), us.key[63] = 0;
    held = NOTHING, page = 0, failures = 0, trouble = "", reading = 0;
    if (!doing) next_at = now;
}

static int any_on(void) {
    for (int i = 0; i < count[1]; i++) if (things[1][i].on && things[1][i].there) return 1;
    return 0;
}

static int at(int x, int y) {
    if (!have) return NOTHING;
    if (hits(x, y, TAB_X, 0, 2 * TAB_W, 130)) return x < TAB_X + TAB_W ? TAB : TAB - 1;
    if (hits(x, y, ALL_X, 0, ALL_W, 130)) return ALL;
    int c = (x - X0) / DX, r = (y - Y0) / DY, i = page * PAGE + r * 3 + c;
    return x >= X0 && y >= Y0 && c < 3 && r < 5 && (x - X0) % DX < TW && (y - Y0) % DY < TH && i < count[tab] ? i : NOTHING;
}

static void redo(int what) {
    int i = what - page * PAGE;
    if (what >= 0) redraw(X0 + i % 3 * DX, Y0 + i / 3 * DY, TW, TH);
    else if (what == ALL) redraw(ALL_X, BAR_Y, ALL_W, BAR_H);
    else if (what != NOTHING) redraw(TAB_X, BAR_Y, 2 * TAB_W, BAR_H);
}

static void touch(int type, int x, int y, uint64_t now) {
    int now_at = at(x, y);
    if (type == DOWN) held = now_at, from_x = x, redo(held);
    if (type == MOVE && held != NOTHING && now_at != held) redo(held), held = NOTHING;
    if (type != UP) return;
    if (held != NOTHING && held == now_at) {
        if (held >= 0) {
            Thing *t = &things[tab][held];
            t->on = !t->on, t->some = 0;
            want(tab, t->id, t->on, now);
            redraw(ALL_X, BAR_Y, ALL_W, BAR_H);
        } else if (held == ALL) {
            int on = !any_on();
            want(0, 0, on, now); // group 0 is every light there is
            for (int k = 0; k < 2; k++) for (int i = 0; i < count[k]; i++) things[k][i].on = (char)on, things[k][i].some = 0;
            redraw_all();
        } else tab = held == TAB - 1, page = 0, redraw_all();
        redo(held);
    } else if (have && (x - from_x > 120 || from_x - x > 120)) {
        int to = page + (x < from_x ? 1 : -1);
        if (to >= 0 && to * PAGE < count[tab]) page = to, redraw_all();
    }
    held = NOTHING;
}

static void name_text(int x, int y, const char *s, int room, uint32_t c, int a) {
    char b[34];
    int n = (int)(add(b, s) - b);
    if (gfx_text_w(F_UI, b) > room) do add(b + --n, ".."); while (n && gfx_text_w(F_UI, b) > room);
    gfx_text(F_UI, x, y, LEFT, b, c, a);
}

void hue_bulb(int cx, int cy, float s, uint32_t c, int a) {
    int r = (int)(34 * s);
    gfx_round(cx - r, cy - r - (int)(12 * s), 2 * r, 2 * r, r, c, a);
    gfx_round(cx - (int)(17 * s), cy + (int)(14 * s), (int)(34 * s), (int)(18 * s), (int)(5 * s), c, a);
    gfx_round(cx - (int)(14 * s), cy + (int)(37 * s), (int)(28 * s), (int)(9 * s), (int)(4 * s), c, a);
}

static void draw_things(void) {
    for (int k = 0; k < PAGE && page * PAGE + k < count[tab]; k++) {
        const Thing *t = &things[tab][page * PAGE + k];
        int x = X0 + k % 3 * DX, y = Y0 + k / 3 * DY, in = held == page * PAGE + k ? 5 : 0, lit = t->on && t->there;
        uint32_t ink = lit ? 0x3a2606 : 0xffffff;
        gfx_round(x + in, y + in, TW - 2 * in, TH - 2 * in, 28, lit ? t->some ? 0xe0b46a : 0xffc857 : 0xffffff, lit ? 255 : in ? 50 : 26);
        hue_bulb(x + 50, y + TH / 2, 0.8f, lit ? 0xffffff : 0x6d6a84, 255);
        name_text(x + 96, y + 48, t->name, TW - 116, ink, t->there ? 255 : 120);
        gfx_text(F_UI, x + 96, y + 88, LEFT, !t->there ? "No power" : t->some ? "Some on" : t->on ? "On" : "Off", ink, lit ? 190 : 130);
    }
    int pages = (count[tab] + PAGE - 1) / PAGE;
    for (int i = 0; pages > 1 && i < pages; i++) gfx_round(W / 2 - pages * 14 + i * 28, 782, 12, 12, 6, 0xffffff, i == page ? 255 : 90);
    if (!count[tab]) gfx_text(F_DATE, W / 2, 440, CENTER, tab ? "No lights on this bridge" : "No rooms yet. Make them in the Hue app.", 0xffffff, 200);
}

static void draw_waiting(void) {
    gfx_round(W / 2 - 130, 210, 260, 260, 60, 0xffffff, 235); // the bridge, with its button
    gfx_round(W / 2 - 55, 285, 110, 110, 55, met ? 0x3d7bfe : 0xb9bfe0, 255);
    gfx_round(W / 2 - 46, 294, 92, 92, 46, 0xffffff, 255);
    const char *head = us.key[0] ? "Asking the Hue Bridge" : met ? "Press the round button on your Hue Bridge" : "Looking for your Hue Bridge";
    gfx_text(F_DATE, W / 2, 570, CENTER, head, 0xffffff, 255);
    gfx_text(F_UI, W / 2, 630, CENTER, *trouble ? trouble : us.key[0] ? "" : met ? "It lets the frame in. This is needed only once." : "It has to be on the same network as the frame.", 0xb9bfe0, 255);
}

static int draw(uint64_t now, int force) {
    (void)now;
    if (!redraw_next(force)) return 0;
    gfx_gradient(0x231a2e, 0x100d18);
    draw_home_button(255, 0);
    gfx_text(F_DATE, 150, 88, LEFT, "Lights", 0xffffff, 255);
    if (!have) return draw_waiting(), 1;
    gfx_round(ALL_X, BAR_Y, ALL_W, BAR_H, 24, 0xffffff, held == ALL ? 90 : 34);
    gfx_text(F_UI, ALL_X + ALL_W / 2, BAR_Y + 50, CENTER, any_on() ? "All off" : "All on", 0xffffff, 255);
    gfx_round(TAB_X, BAR_Y, 2 * TAB_W, BAR_H, 24, 0xffffff, 24);
    for (int i = 0; i < 2; i++) {
        if (i == tab || held == TAB - i) gfx_round(TAB_X + i * TAB_W, BAR_Y, TAB_W, BAR_H, 24, i == tab ? 0xd9487d : 0xffffff, i == tab ? 255 : 60);
        gfx_text(F_UI, TAB_X + i * TAB_W + TAB_W / 2, BAR_Y + 50, CENTER, i ? "Lights" : "Rooms", 0xffffff, 255);
    }
    if (*trouble) gfx_text(F_UI, W / 2, 138, CENTER, trouble, 0xffc857, 255);
    draw_things();
    return 1;
}

const App hue_app = {open, touch, draw};
