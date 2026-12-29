// A touch front end for a coding agent. The agent runs elsewhere: this only sends what you type and
// shows what comes back. With a key to GitHub it goes there (hub.c), otherwise to the PC's bridge.
#include "app.h"
#include "gfx.h"
#include "hub.h"
#include "plat.h"

enum { COLS = 84, LINES = 600, LINE_H = 32, TEXT_MAX = 400 };

static struct { char kind, s[COLS + 1]; } lines[LINES];
static int nlines, scroll; // scroll counts lines up from the newest
static char text[TEXT_MAX + 1], status[48];
static int len, busy, keyboard, was_linked;
static int drag_y, drag_scroll, dragging, down_btn, typing;

static const char *const ideas[3] = {"Add a snake game to the home screen", "Make the clock show the moon phase",
                                     "Add a drawing app with a few colors"};

static int text_top(void) { return 136; }
static int box_y(void) { return keyboard ? 368 : 716; }
static int visible(void) { return (box_y() - 14 - text_top()) / LINE_H; }

static void push_line(char kind, const char *s, int n) {
    if (nlines == LINES) {
        __builtin_memmove(lines, lines + 1, sizeof lines - sizeof lines[0]);
        nlines--;
    }
    lines[nlines].kind = kind;
    __builtin_memcpy(lines[nlines].s, s, n);
    lines[nlines++].s[n] = 0;
    if (scroll) scroll++; // hold still while someone is reading back
    redraw_all();
}

static void push(char kind, const char *s) {
    do {
        int n = 0, cut = 0;
        while (s[n] && n < COLS) {
            if (s[n] == ' ') cut = n;
            n++;
        }
        if (!s[n]) cut = n;
        else if (cut < COLS / 3) cut = COLS; // one very long word
        push_line(kind, s, cut);
        s += cut;
        while (*s == ' ') s++;
    } while (*s);
}

static void set_status(const char *s) {
    int i = 0;
    for (; s[i] && i < (int)sizeof status - 1; i++) status[i] = s[i];
    status[i] = 0;
}

// From the bridge: "AB text" busy, "AI text" idle, "AT text" agent, "AK text" tool, "AE text" error,
// and after a restart "AC" to begin again and "AU text" for what the person had asked.
void code_line(const char *s) {
    char k = *s++;
    if (*s == ' ') s++;
    if (k == 'B' || k == 'I') {
        busy = k == 'B';
        set_status(s);
        redraw_all();
    } else if (k == 'C') nlines = scroll = 0, redraw_all();
    else if (k == 'T' || k == 'K' || k == 'E' || k == 'U') push(k, s);
}

static void send(void) {
    if (!len || busy) return;
    if (hub_ready()) {
        push('U', text);
        hub_ask(text);
        text[len = 0] = 0, keyboard = 0, scroll = 0;
        return;
    }
    char msg[TEXT_MAX + 8] = "ASK ";
    __builtin_memcpy(msg + 4, text, len + 1);
    scroll = 0;
    if (!plat_send(msg)) {
        push('E', "Nobody to ask: connect GitHub, or the PC.");
        return;
    }
    push('U', text);
    text[len = 0] = 0;
    keyboard = 0;
    busy = 1;
    set_status("Sending");
}

// The key to GitHub, typed once. It never shows up in the log.
enum { KEY_MAX = 199, CONNECT_X = 860, CONNECT_W = 190 };
static int asking_key, key_len;
static char key[KEY_MAX + 1];

int code_secret(void) { return asking_key; }

static void end_key(int use) {
    if (use) hub_key(key), hub_open();
    volatile char *p = key;
    for (int i = 0; i <= KEY_MAX; i++) p[i] = 0;
    asking_key = key_len = 0;
    redraw_all();
}

static void key_press(int code) {
    if (code == K_HIDE) return end_key(0);
    if (code == K_SEND) { if (key_len > 20) end_key(1); return; }
    if (code == K_BACK && key_len) key[--key_len] = 0;
    else if (code > 32 && key_len < KEY_MAX) key[key_len++] = (char)code, key[key_len] = 0;
    else return;
    redraw(24, 320, W - 48, 80);
}

static int draw_key(uint64_t now, int force) {
    if (keys_repeat(now)) key_press(K_BACK);
    if (!redraw_next(force)) return 0;
    gfx_gradient(0x1a1428, 0x100c1a);
    draw_home_button(255, 0);
    gfx_text(F_DATE, 150, 88, LEFT, "Connect GitHub", 0xffffff, 255);
    gfx_text(F_SMALL, 50, 170, LEFT, "Claude then works on this system in your repository, without a PC:", 0xcfc6e6, 255);
    gfx_text(F_SMALL, 50, 206, LEFT, hub_repo_name(), 0xc9a6ff, 255);
    gfx_text(F_SMALL, 50, 242, LEFT, "Type a fine-grained access token for only that repository. docs/CLAUDE_ON_GITHUB.md", 0xcfc6e6, 255);
    gfx_text(F_SMALL, 50, 278, LEFT, "in it says how to make one, and how to send it over USB instead of typing.", 0xcfc6e6, 255);
    gfx_round(24, 320, W - 48, 70, 22, 0xffffff, 40);
    const char *p = key_len > 78 ? key + key_len - 78 : key; // shown: nobody types this many letters blind
    int x = gfx_text(F_MONO, 52, 364, LEFT, p, 0xffffff, 255);
    gfx_fill(x + 3, 336, 3, 38, 0xc9a6ff, 255);
    keys_draw("Keep", "Cancel", 0x8a4fd8, 0xb79cf0, key_len <= 20);
    return 1;
}

static void press(int code) { // typing changes little, so only that is drawn
    if (code >= 32 || code == K_BACK) {
        if (code == K_BACK) len -= len > 0;
        else if (len < TEXT_MAX) text[len++] = (char)code;
        text[len] = 0;
        redraw(24, box_y(), W - 48, 62);
        return;
    }
    if (code == K_HIDE) keyboard = 0;
    else if (code == K_SEND) send();
    else return;
    keys_up();
    redraw_all();
}

static void open(uint64_t now) {
    (void)now;
    keys_reset();
    typing = dragging = down_btn = asking_key = 0;
    hub_open();
    redraw_all();
}

static int idea_at(int x, int y) {
    if (nlines || keyboard) return -1;
    for (int i = 0; i < 3; i++)
        if (hits(x, y, 140, 330 + i * 100, 1000, 80)) return i;
    return -1;
}

static void touch(int type, int x, int y, uint64_t now) {
    if (asking_key) {
        if (type == DOWN && y >= KB_Y - 6) key_press(keys_down(x, y, now));
        if (type == UP) keys_up();
        return;
    }
    if (type == DOWN) {
        typing = dragging = down_btn = 0;
        if (keyboard && y >= KB_Y - 6) {
            int code = keys_down(x, y, now);
            typing = 1;
            if (code) press(code);
            return;
        } else if (hits(x, y, 1060, 20, 200, 90)) down_btn = 1;
        else if (!busy && hits(x, y, CONNECT_X - 10, 20, CONNECT_W + 10, 90)) down_btn = 2;
        else if (y > box_y() - 8) keyboard = 1;
        else {
            dragging = 1;
            drag_y = y;
            drag_scroll = scroll;
        }
        redraw_all();
    }
    if (type == MOVE && dragging) {
        int max = nlines - visible(), was = scroll;
        scroll = drag_scroll + (y - drag_y) / LINE_H;
        if (scroll > max) scroll = max;
        if (scroll < 0) scroll = 0;
        if (scroll != was) redraw_all();
    }
    if (type == UP) {
        if (typing) {
            typing = 0;
            keys_up();
            return;
        }
        int idea = dragging && y - drag_y < 20 && drag_y - y < 20 ? idea_at(x, y) : -1;
        if (idea >= 0) {
            for (len = 0; ideas[idea][len]; len++) text[len] = ideas[idea][len];
            text[len] = 0;
            keyboard = 1;
        }
        if (down_btn == 2 && hits(x, y, CONNECT_X - 10, 20, CONNECT_W + 10, 90)) {
            if (hub_ready()) hub_latest();
            else asking_key = 1, keys_reset();
        }
        if (down_btn == 1 && hits(x, y, 1060, 20, 200, 90)) {
            if (busy) hub_ready() ? hub_stop() : (void)plat_send("STOP");
            else {
                if (hub_ready()) hub_new();
                else plat_send("NEW");
                nlines = scroll = 0;
                set_status("");
            }
        }
        redraw_all();
        dragging = down_btn = 0;
    }
}

static int draw(uint64_t now, int force) {
    if (asking_key) return draw_key(now, force);
    if (keys_repeat(now)) press(K_BACK);
    int link = hub_ready() ? 2 : plat_link();
    if (link != was_linked) {
        was_linked = link;
        redraw_all();
        if (!link && busy) {
            busy = 0;
            push('E', "Lost the connection to the PC.");
            set_status("");
        }
    }
    if (!redraw_next(force)) return 0;

    gfx_gradient(0x1a1428, 0x100c1a);
    draw_home_button(255, 0);
    gfx_text(F_DATE, 150, 88, LEFT, "Code", 0xffffff, 255);
    const char *st = !link ? "Not connected" : status[0] ? status : link == 2 ? "Ready, through GitHub" : "Ready, through the PC";
    gfx_round(310, 58, 18, 18, 9, !link ? 0xe85a5a : busy ? 0xf2b632 : 0x3ddc97, 255);
    gfx_text(F_UI, 342, 79, LEFT, st, 0xcfc6e6, 255);
    if (busy || nlines) {
        gfx_round(1070, 28, 180, 76, 24, busy ? 0xc23b4e : 0x3a3357, down_btn ? 180 : 255);
        gfx_text(F_UI, 1160, 78, CENTER, busy ? "Stop" : "New chat", 0xffffff, 255);
    }
    if (!busy && link != 1) {
        gfx_round(CONNECT_X, 28, CONNECT_W, 76, 24, 0x3a3357, down_btn == 2 ? 180 : 255);
        gfx_text(F_UI, CONNECT_X + CONNECT_W / 2, 78, CENTER, link ? "Update" : "Connect", 0xffffff, 255);
    }

    if (!nlines && !keyboard) {
        gfx_text(F_DATE, W / 2, 240, CENTER, "What should we build?", 0xffffff, 255);
        for (int i = 0; i < 3; i++) {
            gfx_round(140, 330 + i * 100, 1000, 80, 26, 0xffffff, 20);
            gfx_text(F_UI, W / 2, 382 + i * 100, CENTER, ideas[i], 0xe8e0fa, 255);
        }
    }
    int rows = visible(), max = nlines > rows ? nlines - rows : 0;
    if (scroll > max) scroll = max;
    int first = max - scroll;
    for (int i = 0; i < rows && first + i < nlines; i++) {
        char k = lines[first + i].kind;
        uint32_t c = k == 'U' ? 0xc9a6ff : k == 'K' ? 0x7f8fb8 : k == 'E' ? 0xff8f7a : 0xeeeaf6;
        int y = text_top() + i * LINE_H;
        if (k == 'U') gfx_fill(28, y, 5, LINE_H, 0x8a4fd8, 255);
        gfx_text(F_MONO, 46, y + 24, LEFT, lines[first + i].s, c, 255);
    }
    if (max) {
        int h = rows * LINE_H, bar = h * rows / nlines;
        gfx_round(1262, text_top() + (h - bar) * first / max, 6, bar, 3, 0xffffff, 90);
    }

    int y = box_y();
    gfx_round(24, y, W - 48, 62, 22, 0xffffff, keyboard ? 40 : 24);
    if (!len) gfx_text(F_UI, 52, y + 43, LEFT, keyboard ? "Type a request" : "Tap to type", 0xffffff, 120);
    else {
        const char *p = text;
        while (*p && gfx_text_w(F_UI, p) > W - 130) p++; // keep the end in view
        int x = gfx_text(F_UI, 52, y + 43, LEFT, p, 0xffffff, 255);
        if (keyboard) gfx_fill(x + 3, y + 12, 3, 38, 0xc9a6ff, 255);
    }
    if (keyboard) keys_draw("Send", "Hide", 0x8a4fd8, 0xb79cf0, busy);
    return 1;
}

const App code_app = {open, touch, draw};
