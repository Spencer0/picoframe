// Lights: rooms, zones and lights on a Philips Hue Bridge, over the Wi-Fi of the house. The bridge is found by
// asking the network for one (net.c, names that end in .local) and lets us in after a press on its button.
#include "app.h"
#include "gfx.h"
#include "http.h"
#include "json.h"
#include "plat.h"

#define BRIDGE "http://_hue._tcp.local/api"
enum { X0 = 40, Y0 = 146, TW = 386, TH = 126, DX = 407, DY = 140, PAGE = 12, TAB_X = 560, TAB_W = 227, ALL_X = 320, ALL_W = 220, BAR_Y = 28, BAR_H = 76, FOOT_Y = 706 };
enum { ROOMS, LIGHTS, ZONES, TABS };
enum { NOTHING = -1, ALL = -2, PAGES = -3, TAB = -4 }; // TAB - i: that tab
enum { DIMS = 1, COLORS = 2 }; // what a light can do
enum { MOST = 64, REST = 3000000, SOON = 700000 };
enum { IDLE, PAIRING, READING, SETTING };
typedef struct {
    int id, hue;           // hue: 0 to 65535 around the wheel, -1 for a white
    char name[30];
    char on, some, there;  // some: a room with only a few on
    uint8_t can, bri;      // of a light. A room goes by the lights in it
    short in[MOST];        // those lights, up to a 0
} Thing;

static struct { char key[64]; } us;
static Thing things[TABS][MOST];
static int count[TABS], tab, page, held = NOTHING, from_x, from_y;
static int moving, from_bri; // moving: the finger left the spot. SLIDING changes the brightness of the held one
enum { STILL, SLIDING, ELSEWHERE };
static int doing, request, reading, loaded, have, failures, met, watching;
static uint64_t next_at, asked_at, tapped_at, set_at, held_at;
static struct { int light, id, on, bri, hue, mood, tries; } wants[8]; // what was tapped and not yet sent; -1: leave it

// One room or light by itself: how bright, and which color. Whites are left out on request.
enum { BACK_X = 980, TURN_X = 700, SLIDE_Y = 190, SLIDE_H = 130, MOOD_Y = 366, MOOD_H = 104, DOT_Y = 580, DOT = 132, DOT_STEP = 152, COLOR_COUNT = 8 };
enum { SLIDER = 1, TURN, BACK, MOODS, DOTS = MOODS + 3 };
// The favorites. A room that has a scene with that name gets it, as in the Hue app. Another gets this.
static const struct { const char *name; int bri, ct; } moods[3] = {{"Read", 254, 346}, {"Relax", 144, 447}, {"Rest", 60, 500}};
static struct { short room; char mood, id[33], when[20]; } scenes[128];
static int scene_count, scenes_read;
static const struct { int hue; uint32_t rgb; } colors[COLOR_COUNT] = {
    {0, 0xf03a2e}, {5000, 0xff7a1a}, {9000, 0xf2b200}, {25500, 0x2fb84a}, {35000, 0x14b3b0}, {46000, 0x2f6bff}, {50000, 0x8a4dff}, {57000, 0xf0479b}};
static int one_id, one_held; // 0: the list
static int nwants;
static const char *trouble = "";

static char *add(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return *p = 0, p;
}

static void send(int what, const char *method, const char *path, const char *say, uint64_t now) {
    static char address[200], body[80];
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

static int read_kind(int kind_of, const char *s) { // 1 if anything is different now
    int lights = kind_of == LIGHTS;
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
        if (!lights && kind[0] != (kind_of == ZONES ? 'Z' : 'R')) continue; // nor what apps made for themselves
        t->id = (int)json_number(id);
        json_text(json_member(v, "name"), t->name, sizeof t->name);
        t->on = (char)yes(state, lights ? "on" : "any_on");
        t->some = (char)(!lights && t->on && !yes(state, "all_on"));
        t->there = (char)(!lights || yes(state, "reachable"));
        t->hue = -1;
        if (lights && state) {
            const char *bri = json_member(state, "bri"), *hue = json_member(state, "hue"), *mode = json_member(state, "colormode");
            char how[3] = "";
            if (mode) json_text(mode, how, sizeof how);
            t->can = (uint8_t)((bri ? DIMS : 0) | (hue ? COLORS : 0));
            t->bri = (uint8_t)json_number(bri);
            if (hue && how[0] != 'c' && json_number(json_member(state, "sat")) > 80) t->hue = (int)(json_number(hue) & 0xffff);
        }
        const char *in = lights ? 0 : json_member(v, "lights");
        if (in && *in == '[') for (int i = 0; i < MOST - 1 && *(in = json_blank(in + 1)) == '"'; i++, in = json_blank(json_after(in))) {
            char number[8];
            json_text(in, number, sizeof number);
            t->in[i] = (short)json_number(number);
        }
        n++;
    }
    int same = n == count[kind_of] && !__builtin_memcmp(fresh, things[kind_of], sizeof fresh);
    count[kind_of] = n;
    __builtin_memcpy(things[kind_of], fresh, sizeof fresh);
    if (kind_of == tab && page * PAGE >= n) page = 0;
    return !same;
}

static int read_things(int lights, const char *s) { // rooms and zones come in one answer
    return lights ? read_kind(LIGHTS, s) : read_kind(ROOMS, s) | read_kind(ZONES, s);
}

static int plain(const char *s) { // letters, digits and dashes: safe in an address
    const char *k = s;
    while ((*k >= '0' && *k <= '9') || ((*k | 32) >= 'a' && (*k | 32) <= 'z') || *k == '-') k++;
    return k > s && !*k;
}

static void read_scenes(const char *s) {
    const char *id, *v;
    scene_count = 0;
    s = json_blank(s);
    if (*s++ != '{') return;
    while (json_pair(&s, &id, &v)) {
        char name[12], room[8], key[33], when[20];
        json_text(json_member(v, "name"), name, sizeof name);
        json_text(json_member(v, "group"), room, sizeof room);
        json_text(id - 1, key, sizeof key);
        json_text(json_member(v, "lastupdated"), when, sizeof when);
        if (!json_number(room) || !plain(key)) continue;
        for (int m = 0; m < 3; m++) {
            const char *a = name, *b = moods[m].name;
            while (*a && *a == *b) a++, b++;
            if (*a || *b) continue;
            int i = 0, newer = 0;
            while (i < scene_count && !(scenes[i].room == (short)json_number(room) && scenes[i].mood == m)) i++;
            if (i == 128) return;
            if (i < scene_count) for (int k = 0; k < 19 && !newer; k++) newer = when[k] - scenes[i].when[k];
            if (i < scene_count && newer <= 0) continue; // two with the same name: the one made last
            if (i == scene_count) scene_count++;
            scenes[i].room = (short)json_number(room), scenes[i].mood = (char)m;
            __builtin_memcpy(scenes[i].id, key, sizeof key), __builtin_memcpy(scenes[i].when, when, sizeof when);
        }
    }
}

static void say(const char *s) {
    if (s != trouble) trouble = s, redraw_all();
}

static void forget(void) {
    us.key[0] = 0, have = met = count[ROOMS] = count[LIGHTS] = count[ZONES] = nwants = 0;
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
        nwants--, tapped_at = now, next_at = nwants ? now : now + SOON; // then look what became of it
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
        if (!plain(us.key)) { us.key[0] = 0; return; }
        plat_save("hue", &us, sizeof us);
        plat_log("hue: the bridge let us in");
        next_at = now, reading = 0, redraw_all();
    } else if (kind == 1) forget(); // it does not know us any more
    else if (was == READING) {
        if (reading == 2) {
            char b[40], *p = add(b, "hue: favorite scenes: ");
            read_scenes(http_body), scenes_read = 1, reading = 0;
            put_num(p, (unsigned)scene_count, 1), plat_log(b);
            return;
        }
        if (tapped_at >= asked_at || nwants) { next_at = now + SOON, reading = 0; return; } // from before the last tap
        if (read_things(reading, http_body)) redraw_all();
        if (!reading) reading = 1, next_at = now;
        else {
            reading = scenes_read ? 0 : 2;
            if (reading) next_at = now;
            if (!have) have = 1, redraw_all();
        }
    }
}

void hue_poll(uint64_t now, int watched) {
    int joined;
    watching = watched;
    if (doing) return answered(now);
    if (nwants && now >= next_at && (watched || http_idle())) {
        if (now - set_at < (wants[0].light ? 120000 : 400000)) return; // a room takes the bridge longer
        set_at = now;
        char path[40], what[80], *p = put_num(add(path, wants[0].light ? "/lights/" : "/groups/"), (unsigned)wants[0].id, 1);
        add(p, wants[0].light ? "/state" : "/action");
        const char *scene = 0;
        int m = wants[0].mood;
        for (int i = 0; m >= 0 && !wants[0].light && i < scene_count; i++) if (scenes[i].room == wants[0].id && scenes[i].mood == m) scene = scenes[i].id;
        p = add(what, scene ? "{\"scene\":\"" : wants[0].on ? "{\"on\":true" : "{\"on\":false");
        if (scene) p = add(add(p, scene), "\"");
        else if (m >= 0) p = put_num(add(put_num(add(p, ",\"bri\":"), (unsigned)moods[m].bri, 1), ",\"ct\":"), (unsigned)moods[m].ct, 1);
        if (wants[0].on && wants[0].bri >= 0) p = put_num(add(p, ",\"bri\":"), (unsigned)wants[0].bri, 1);
        if (wants[0].on && wants[0].hue >= 0) p = add(put_num(add(p, ",\"hue\":"), (unsigned)wants[0].hue, 1), ",\"sat\":254");
        add(p, "}");
        return send(SETTING, "PUT", path, what, now);
    }
    if (!watched || now < next_at) return;
    plat_network(&joined);
    if (!joined) {
        next_at = now + 500000;
        return say("The frame is not on Wi-Fi. Pick a network in Settings.");
    }
    if (!us.key[0]) send(PAIRING, "POST", "", "{\"devicetype\":\"picoframe#frame\"}", now);
    else send(READING, "GET", reading == 2 ? "/scenes" : reading ? "/lights" : "/groups", "", now);
}

static void want(int light, int id, int on, int bri, int hue, int mood, uint64_t now) {
    int i = doing == SETTING; // the first one is on its way already
    while (i < nwants && !(wants[i].light == light && wants[i].id == id && (mood >= 0 || wants[i].mood < 0))) i++;
    if (i == 8) return;
    if (i == nwants) nwants++, wants[i].bri = wants[i].hue = wants[i].mood = -1;
    if (mood >= 0) wants[i].bri = wants[i].hue = -1, wants[i].mood = mood; // in place of what was still to come
    wants[i].light = light, wants[i].id = id, wants[i].on = on, wants[i].tries = 0;
    if (bri >= 0) wants[i].bri = bri;
    if (hue >= 0) wants[i].hue = hue;
    tapped_at = now, next_at = doing ? next_at : now;
}

static void open(uint64_t now) {
    if (!loaded) loaded = 1, plat_load("hue", &us, sizeof us), us.key[63] = 0;
    held = NOTHING, moving = STILL, page = 0, one_id = one_held = 0, failures = 0, trouble = "", reading = scenes_read = 0;
    if (!doing) next_at = now;
}

// The lights that go with a room or a light, one after the other. Start with *k at 0.
static Thing *next_light(const Thing *t, int light, int *k) {
    if (light) return (*k)++ ? 0 : (Thing *)t;
    while (*k < MOST && t->in[*k]) {
        int id = t->in[(*k)++];
        for (int i = 0; i < count[1]; i++) if (things[1][i].id == id) return &things[1][i];
    }
    return 0;
}

static int can(const Thing *t, int light) {
    int all = 0, k = 0;
    for (const Thing *l; (l = next_light(t, light, &k));) all |= l->can;
    return all;
}

static int percent(const Thing *t, int light) { // of those that are on; 0 if none can tell
    int sum = 0, n = 0, k = 0;
    for (const Thing *l; (l = next_light(t, light, &k));) if (l->on && l->there && l->can & DIMS) sum += l->bri, n++;
    int p = n ? (sum * 100 / n + 127) / 254 : 0;
    return n && !p ? 1 : p;
}

static int color_of(const Thing *t, int light) { // the nearest of ours, or -1 if they are white, or not alike
    int found = -1, k = 0;
    for (const Thing *l; (l = next_light(t, light, &k));) {
        if (!l->on || !l->there || !(l->can & COLORS)) continue;
        int best = -1, least = 65536;
        for (int i = 0; l->hue >= 0 && i < COLOR_COUNT; i++) {
            int d = l->hue - colors[i].hue;
            if (d < 0) d = -d;
            if (d > 32768) d = 65536 - d;
            if (d < least) least = d, best = i;
        }
        if (best < 0 || (found >= 0 && found != best)) return -1;
        found = best;
    }
    return found;
}

// The other rooms and zones with these lights: on or not, before the bridge says so.
static void others_follow(const Thing *t) {
    for (int g = 0; g < TABS; g++) for (int i = 0; g != LIGHTS && i < count[g]; i++) {
        Thing *o = &things[g][i];
        int k = 0, all = 0, lit = 0;
        if (o == t) continue;
        for (const Thing *l; (l = next_light(o, 0, &k));) all++, lit += l->on != 0;
        if (all) o->on = lit > 0, o->some = lit > 0 && lit < all;
    }
}

// Shows at once what was asked for, and asks the bridge.
static void set(Thing *t, int light, int on, int bri, int hue, int mood, uint64_t now) {
    int k = 0;
    t->on = (char)on, t->some = 0;
    for (Thing *l; (l = next_light(t, light, &k));) {
        l->on = (char)on;
        if (bri >= 0 && l->can & DIMS) l->bri = (uint8_t)bri;
        if (hue >= 0 && l->can & COLORS) l->hue = hue;
        if (mood >= 0) l->bri = l->can & DIMS ? (uint8_t)moods[mood].bri : 0, l->hue = -1; // the bridge tells the rest
    }
    others_follow(t);
    want(light, t->id, on, bri, hue, mood, now);
}

static Thing *the_one(void) {
    for (int i = 0; one_id && i < count[tab]; i++) if (things[tab][i].id == one_id) return &things[tab][i];
    return 0;
}

static int any_on(void) {
    for (int i = 0; i < count[1]; i++) if (things[1][i].on && things[1][i].there) return 1;
    return 0;
}

static int pages(void) { return (count[tab] + PAGE - 1) / PAGE; }

static int at(int x, int y) {
    if (!have) return NOTHING;
    if (hits(x, y, TAB_X, 0, TABS * TAB_W, 130)) return TAB - (x - TAB_X) / TAB_W;
    if (hits(x, y, ALL_X, 0, ALL_W, 130)) return ALL;
    if (y >= FOOT_Y + 44 && pages() > 1) return PAGES;
    int c = (x - X0) / DX, r = (y - Y0) / DY, i = page * PAGE + r * 3 + c;
    return x >= X0 && y >= Y0 && c < 3 && r < PAGE / 3 && (x - X0) % DX < TW && (y - Y0) % DY < TH && i < count[tab] ? i : NOTHING;
}

static void redo(int what) {
    int i = what - page * PAGE;
    if (what >= 0) redraw(X0 + i % 3 * DX, Y0 + i / 3 * DY, TW, TH);
    else if (what == ALL) redraw(ALL_X, BAR_Y, ALL_W, BAR_H);
    else if (what <= TAB) redraw(TAB_X, BAR_Y, TABS * TAB_W, BAR_H);
}

static int look_of(int i) { // another number when that tile looks different
    const Thing *t = &things[tab][i];
    return (t->on | t->some << 1) + percent(t, tab == LIGHTS) * 4 + color_of(t, tab == LIGHTS) * 1000;
}

static void slide_to(Thing *t, int p, uint64_t now) { // draws again only what that changes: a whole screen takes too long
    int was[PAGE], first = page * PAGE, lit = any_on();
    for (int i = 0; i < PAGE && first + i < count[tab]; i++) was[i] = look_of(first + i);
    set(t, tab == LIGHTS, 1, (p * 254 + 50) / 100, -1, -1, now);
    for (int i = 0; i < PAGE && first + i < count[tab]; i++) if (look_of(first + i) != was[i]) redo(first + i);
    if (any_on() != lit) redo(ALL);
}

static void show_one(int i) { one_id = things[tab][i].id, one_held = 0, held = NOTHING, redraw_all(); }

static void touch_one(Thing *t, int type, int x, int y, uint64_t now) {
    int light = tab == LIGHTS, abilities = can(t, light), what = 0, dot = (x - X0) / DOT_STEP;
    if (abilities & DIMS && hits(x, y, 0, SLIDE_Y - 10, W, SLIDE_H + 20)) what = SLIDER;
    else if (abilities & DIMS && hits(x, y, X0, MOOD_Y, W - 2 * X0, MOOD_H) && (x - X0) / DX < 3) what = MOODS + (x - X0) / DX;
    else if (hits(x, y, TURN_X, 0, 260, 130)) what = TURN;
    else if (hits(x, y, BACK_X, 0, 300, 130)) what = BACK;
    else if (abilities & COLORS && hits(x, y, X0, DOT_Y - 10, W - 2 * X0, DOT + 20) && dot < COLOR_COUNT) what = DOTS + dot;
    if (type == DOWN) one_held = what;
    if (one_held == SLIDER) { // follows the finger, also when it wanders off
        int bri = (x - X0) * 254 / (W - 2 * X0);
        bri = bri < 1 ? 1 : bri > 254 ? 254 : bri;
        if (!t->on || percent(t, light) != (bri * 100 + 127) / 254 || type == UP) set(t, light, 1, bri, -1, -1, now);
        redraw(0, SLIDE_Y - 64, W, SLIDE_H + 64), redraw(TURN_X, BAR_Y, 260, BAR_H);
    } else if (type == UP && one_held && one_held == what) {
        if (what == TURN) set(t, light, !t->on, -1, -1, -1, now);
        else if (what == BACK) one_id = 0;
        else if (what < DOTS) set(t, light, 1, -1, -1, what - MOODS, now);
        else set(t, light, 1, -1, colors[what - DOTS].hue, -1, now);
    }
    if (type == UP) one_held = 0;
    if (type != MOVE && what != SLIDER) redraw_all();
}

static void touch(int type, int x, int y, uint64_t now) {
    int now_at = at(x, y);
    Thing *one = the_one();
    if (one) return touch_one(one, type, x, y, now);
    if (type == DOWN) held = now_at, held_at = now, from_x = x, from_y = y, moving = STILL, redo(held);
    int dx = x - from_x, dy = y - from_y, far = dx > 16 || dx < -16 || dy > 16 || dy < -16;
    if (type != DOWN && moving == STILL && held != NOTHING && (now_at != held || far)) {
        int across = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy);
        Thing *t = held >= 0 ? &things[tab][held] : 0;
        if (t && across && t->there && can(t, tab == LIGHTS) & DIMS) {
            moving = SLIDING, from_bri = t->on ? percent(t, tab == LIGHTS) : 0;
            from_x += dx > 0 ? 16 : -16, dx = x - from_x, redo(held); // it starts from here, without a jump
        } else moving = ELSEWHERE, redo(held), held = NOTHING;
    }
    if (moving == SLIDING && held >= 0 && held < count[tab]) {
        Thing *t = &things[tab][held];
        int p = from_bri + dx * 100 / TW; // the width of a tile is all there is
        p = p < 1 ? 1 : p > 100 ? 100 : p;
        if (!t->on || percent(t, tab == LIGHTS) != p) slide_to(t, p, now);
        if (type == UP) held = NOTHING, redraw_all();
    }
    if (type != UP) return;
    if (held != NOTHING && held == now_at) {
        if (held >= 0) {
            Thing *t = &things[tab][held];
            set(t, tab == LIGHTS, !t->on, -1, -1, -1, now);
            redraw_all(); // others may share a light with it
        } else if (held == ALL) {
            int on = !any_on();
            want(0, 0, on, -1, -1, -1, now); // group 0 is every light there is
            for (int k = 0; k < TABS; k++) for (int i = 0; i < count[k]; i++) things[k][i].on = (char)on, things[k][i].some = 0;
            redraw_all();
        } else if (held == PAGES) page = (page + 1) % pages(), redraw_all();
        else tab = TAB - held, page = 0, redraw_all();
    } else if (have && moving != SLIDING && (dy > 90 || dy < -90)) {
        int to = page + (dy < 0 ? 1 : -1);
        if (to >= 0 && to < pages()) page = to, redraw_all();
    }
    held = NOTHING, moving = STILL;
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
    int l0 = gfx_left, t0 = gfx_top, r0 = gfx_right, b0 = gfx_bottom, light = tab == LIGHTS;
    for (int k = 0; k < PAGE && page * PAGE + k < count[tab]; k++) {
        const Thing *t = &things[tab][page * PAGE + k];
        int x = X0 + k % 3 * DX, y = Y0 + k / 3 * DY, down = held == page * PAGE + k, in = down && moving == STILL ? 5 : 0, lit = t->on && t->there;
        int c = lit ? color_of(t, light) : -1, p = lit ? percent(t, light) : 0;
        uint32_t full = c >= 0 ? gfx_mix(colors[c].rgb, 0x231a2e, 60) : t->some ? 0xe0b46a : 0xffc857;
        char b[24], *e = add(b, !t->there ? "No power" : t->some ? "Some on" : t->on ? "On" : "Off");
        if (p) add(put_num(add(e, ", "), (unsigned)p, 1), "%");
        // As far as it is bright the tile has its color. The words go over both parts, each in an ink that shows.
        int end = x + (lit && p ? TW * p / 100 : lit ? TW : 0);
        for (int half = 0; half < 2; half++) {
            int left = half ? end : x, right = half ? x + TW : end;
            gfx_clip(left > l0 ? left : l0, t0, right < r0 ? right : r0, b0);
            if (gfx_left >= gfx_right) continue;
            uint32_t ink = !half && c < 0 ? 0x3a2606 : 0xffffff;
            if (lit) gfx_round(x + in, y + in, TW - 2 * in, TH - 2 * in, 28, half ? gfx_mix(full, 0x231a2e, 175) : full, 255);
            else gfx_round(x + in, y + in, TW - 2 * in, TH - 2 * in, 28, 0xffffff, in ? 50 : 26);
            hue_bulb(x + 50, y + TH / 2, 0.7f, lit ? 0xffffff : 0x8d8aa4, 255);
            name_text(x + 98, y + 56, t->name, TW - 112, ink, t->there ? 255 : 120);
            gfx_text(F_UI, x + 98, y + 98, LEFT, b, ink, lit ? 200 : 130);
        }
        gfx_clip(l0, t0, r0, b0);
    }
    int many = pages();
    if (count[tab]) gfx_text(F_UI, W / 2, FOOT_Y + 34, CENTER, "Tap: on or off      Slide: brightness      Hold: color", 0xb9bfe0, 255);
    for (int i = 0; many > 1 && i < many; i++) gfx_round(W / 2 - many * 20 + i * 40 + 11, FOOT_Y + 58, 18, 18, 9, 0xffffff, i == page ? 255 : 90);
    static const char *const none[TABS] = {"No rooms yet. Make them in the Hue app.", "No lights on this bridge", "No zones yet. Make them in the Hue app."};
    if (!count[tab]) gfx_text(F_DATE, W / 2, 440, CENTER, none[tab], 0xffffff, 200);
}

static void draw_waiting(void) {
    gfx_round(W / 2 - 130, 210, 260, 260, 60, 0xffffff, 235); // the bridge, with its button
    gfx_round(W / 2 - 55, 285, 110, 110, 55, met ? 0x3d7bfe : 0xb9bfe0, 255);
    gfx_round(W / 2 - 46, 294, 92, 92, 46, 0xffffff, 255);
    const char *head = us.key[0] ? "Asking the Hue Bridge" : met ? "Press the round button on your Hue Bridge" : "Looking for your Hue Bridge";
    gfx_text(F_DATE, W / 2, 570, CENTER, head, 0xffffff, 255);
    gfx_text(F_UI, W / 2, 630, CENTER, *trouble ? trouble : us.key[0] ? "" : met ? "It lets the frame in. This is needed only once." : "It has to be on the same network as the frame.", 0xb9bfe0, 255);
}

static void draw_one(const Thing *t) {
    int light = tab == LIGHTS, abilities = can(t, light), lit = t->on && t->there, p = lit ? percent(t, light) : 0, c = lit ? color_of(t, light) : -1;
    name_text(150, 82, t->name, TURN_X - 170, 0xffffff, 255);
    gfx_round(TURN_X, BAR_Y, 260, BAR_H, 24, 0xffffff, one_held == TURN ? 90 : 34);
    gfx_text(F_UI, TURN_X + 130, BAR_Y + 50, CENTER, t->on ? "Turn off" : "Turn on", 0xffffff, 255);
    gfx_round(BACK_X, BAR_Y, 260, BAR_H, 24, 0xd9487d, one_held == BACK ? 180 : 255);
    gfx_text(F_UI, BACK_X + 130, BAR_Y + 50, CENTER, "Back", 0xffffff, 255);
    if (!t->there) gfx_text(F_UI, 150, 124, LEFT, "No power, or out of reach", 0xffc857, 255);
    if (!(abilities & DIMS)) {
        gfx_text(F_DATE, W / 2, 440, CENTER, "This one only goes on and off", 0xffffff, 200);
        return;
    }
    char b[8] = "Off";
    if (p) add(put_num(b, (unsigned)p, 1), "%");
    gfx_text(F_UI, X0 + 10, SLIDE_Y - 22, LEFT, "Brightness", 0xb9bfe0, 255);
    gfx_text(F_UI, W - X0 - 10, SLIDE_Y - 22, RIGHT, b, 0xffffff, 255);
    gfx_round(X0, SLIDE_Y, W - 2 * X0, SLIDE_H, 44, 0xffffff, 26);
    if (p) {
        int w = (W - 2 * X0) * p / 100;
        gfx_round(X0, SLIDE_Y, w < 88 ? 88 : w, SLIDE_H, 44, c >= 0 ? colors[c].rgb : 0xffc857, 255);
        gfx_round(X0 + (w < 88 ? 88 : w) - 30, SLIDE_Y + 40, 10, SLIDE_H - 80, 5, 0xffffff, 230);
    }
    for (int i = 0; i < 3; i++) {
        gfx_round(X0 + i * DX, MOOD_Y, TW, MOOD_H, 28, 0xffffff, one_held == MOODS + i ? 90 : 34);
        gfx_text(F_DATE, X0 + i * DX + TW / 2, MOOD_Y + 70, CENTER, moods[i].name, 0xffffff, 255);
    }
    if (!(abilities & COLORS)) return;
    gfx_text(F_UI, X0 + 10, DOT_Y - 30, LEFT, "Color", 0xb9bfe0, 255);
    for (int i = 0; i < COLOR_COUNT; i++) {
        int x = X0 + i * DOT_STEP, in = one_held == DOTS + i ? 8 : 0;
        if (i == c) gfx_round(x - 8, DOT_Y - 8, DOT + 16, DOT + 16, 48, 0xffffff, 255), gfx_round(x - 2, DOT_Y - 2, DOT + 4, DOT + 4, 42, 0x1a1524, 255), in = 6;
        gfx_round(x + in, DOT_Y + in, DOT - 2 * in, DOT - 2 * in, 40, colors[i].rgb, 255);
    }
}

static int draw(uint64_t now, int force) {
    if (held >= 0 && held < count[tab] && moving == STILL && now - held_at > 600000) show_one(held); // held down for a moment
    if (!redraw_next(force)) return 0;
    gfx_gradient(0x231a2e, 0x100d18);
    draw_home_button(255, 0);
    const Thing *one = have ? the_one() : 0;
    if (one) return draw_one(one), 1;
    gfx_text(F_DATE, 150, 88, LEFT, "Lights", 0xffffff, 255);
    if (!have) return draw_waiting(), 1;
    gfx_round(ALL_X, BAR_Y, ALL_W, BAR_H, 24, 0xffffff, held == ALL ? 90 : 34);
    gfx_text(F_UI, ALL_X + ALL_W / 2, BAR_Y + 50, CENTER, any_on() ? "All off" : "All on", 0xffffff, 255);
    gfx_round(TAB_X, BAR_Y, TABS * TAB_W, BAR_H, 24, 0xffffff, 24);
    static const char *const names[TABS] = {"Rooms", "Lights", "Zones"};
    for (int i = 0; i < TABS; i++) {
        if (i == tab || held == TAB - i) gfx_round(TAB_X + i * TAB_W, BAR_Y, TAB_W, BAR_H, 24, i == tab ? 0xd9487d : 0xffffff, i == tab ? 255 : 60);
        gfx_text(F_UI, TAB_X + i * TAB_W + TAB_W / 2, BAR_Y + 50, CENTER, names[i], 0xffffff, 255);
    }
    if (*trouble) gfx_text(F_UI, W / 2, 138, CENTER, trouble, 0xffc857, 255);
    draw_things();
    return 1;
}

const App hue_app = {open, touch, draw};
