// A touch front end for a coding agent. The agent runs on the PC: this only sends
// what you type and shows what comes back, through the bridge.
#include "app.h"
#include "gfx.h"
#include "plat.h"

enum { COLS = 84, LINES = 600, LINE_H = 32, TEXT_MAX = 400, KEYS = 48 };
enum { K_SHIFT = 1, K_BACK, K_SYM, K_SEND, K_HIDE };
enum { KB_Y = 440, KB_H = 90 };

static struct { char kind, s[COLS + 1]; } lines[LINES];
static int nlines, scroll; // scroll counts lines up from the newest
static char text[TEXT_MAX + 1], status[48];
static int len, busy, dirty = 1, keyboard, shift, sym, held = -1, was_linked;
static int drag_y, drag_scroll, dragging, down_btn;
static uint64_t repeat_at;

typedef struct { int x, y, w, code; } Key;
static Key keys[KEYS];
static int nkeys;

static const char *const ideas[3] = {"Make a small web page game", "Write a Python script that renames photos by date",
                                     "Explain the files in this folder"};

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
    dirty = 1;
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
        dirty = 1;
    } else if (k == 'C') nlines = scroll = 0, dirty = 1;
    else if (k == 'T' || k == 'K' || k == 'E' || k == 'U') push(k, s);
}

static void key(int x, int row, int w, int code) { keys[nkeys++] = (Key){x, KB_Y + row * KB_H, w, code}; }

static void layout(void) {
    static const char *const rows[2][3] = {{"qwertyuiop", "asdfghjkl", "zxcvbnm"}, {"1234567890", "@#$%&-+()", "*\"':;!?"}};
    nkeys = 0;
    for (int r = 0; r < 3; r++) {
        const char *s = rows[sym][r];
        int x = r == 0 ? 0 : r == 1 ? 64 : 192;
        for (; *s; s++, x += 128) key(x, r, 128, shift && !sym ? *s - 32 : *s);
    }
    key(0, 2, 192, K_SHIFT);
    key(1088, 2, 192, K_BACK);
    key(0, 3, 160, K_SYM);
    key(160, 3, 110, ',');
    key(270, 3, 110, sym ? '_' : '/');
    key(380, 3, 480, ' ');
    key(860, 3, 110, '.');
    key(970, 3, 130, K_HIDE);
    key(1100, 3, 180, K_SEND);
}

static void send(void) {
    if (!len || busy) return;
    char msg[TEXT_MAX + 8] = "ASK ";
    __builtin_memcpy(msg + 4, text, len + 1);
    scroll = 0;
    if (!plat_send(msg)) {
        push('E', "The PC bridge is not connected.");
        return;
    }
    push('U', text);
    text[len = 0] = 0;
    keyboard = 0;
    busy = 1;
    set_status("Sending");
}

// Typing changes little, so only that is drawn: one area at a time, the first at once.
static struct { int x, y, w, h; } areas[6];
static int nareas;

static void redo(int x, int y, int w, int h) {
    if (nareas == 6) dirty = 1;
    else areas[nareas].x = x, areas[nareas].y = y, areas[nareas].w = w, areas[nareas++].h = h;
}

static void redo_key(int code) {
    layout();
    for (int i = 0; i < nkeys; i++) if (keys[i].code == code) redo(keys[i].x, keys[i].y, keys[i].w, KB_H);
}

static void press(int code) {
    if (code >= 32 || code == K_BACK) {
        if (code == K_BACK) len -= len > 0;
        else if (len < TEXT_MAX) text[len++] = (char)code;
        text[len] = 0;
        redo(24, box_y(), W - 48, 62);
        if (code != K_BACK && shift) shift = 0, redo_key(K_SHIFT);
        return;
    }
    if (code == K_SHIFT) {
        shift = !shift;
        return;
    }
    if (code == K_SYM) sym = !sym;
    else if (code == K_HIDE) keyboard = 0;
    else if (code == K_SEND) send();
    dirty = 1;
}

static void open(uint64_t now) {
    (void)now;
    held = -1;
    dragging = down_btn = 0;
    dirty = 1;
}

static int idea_at(int x, int y) {
    if (nlines || keyboard) return -1;
    for (int i = 0; i < 3; i++)
        if (hits(x, y, 140, 330 + i * 100, 1000, 80)) return i;
    return -1;
}

static void touch(int type, int x, int y, uint64_t now) {
    if (type == DOWN) {
        held = -1;
        dragging = down_btn = 0;
        if (keyboard && y >= KB_Y) {
            layout();
            for (int i = 0; i < nkeys; i++)
                if (hits(x, y, keys[i].x, keys[i].y, keys[i].w, KB_H)) held = keys[i].code;
            if (held >= 0) press(held), redo_key(held);
            if (!keyboard) held = -1;
            repeat_at = now + 450000;
        } else if (hits(x, y, 1060, 20, 200, 90)) down_btn = 1;
        else if (y > box_y() - 8) keyboard = 1;
        else {
            dragging = 1;
            drag_y = y;
            drag_scroll = scroll;
        }
        if (held < 0) dirty = 1;
    }
    if (type == MOVE && dragging) {
        int max = nlines - visible(), was = scroll;
        scroll = drag_scroll + (y - drag_y) / LINE_H;
        if (scroll > max) scroll = max;
        if (scroll < 0) scroll = 0;
        dirty |= scroll != was;
    }
    if (type == UP) {
        int idea = dragging && y - drag_y < 20 && drag_y - y < 20 ? idea_at(x, y) : -1;
        if (idea >= 0) {
            for (len = 0; ideas[idea][len]; len++) text[len] = ideas[idea][len];
            text[len] = 0;
            keyboard = 1;
        }
        if (down_btn && hits(x, y, 1060, 20, 200, 90)) {
            if (busy) plat_send("STOP");
            else {
                plat_send("NEW");
                nlines = scroll = 0;
                set_status("");
            }
        }
        if (held >= 0) {
            int was = held;
            held = -1;
            redo_key(was);
        } else dirty = 1;
        dragging = down_btn = 0;
    }
}

static void draw_keyboard(void) {
    layout();
    gfx_fill(0, KB_Y - 6, W, H - KB_Y + 6, 0x0c0a14, 255);
    for (int i = 0; i < nkeys; i++) {
        Key k = keys[i];
        int special = k.code < 32, on = k.code == held || (k.code == K_SHIFT && shift);
        uint32_t c = k.code == K_SEND ? 0x8a4fd8 : special ? 0x2a2440 : 0x3a3357;
        gfx_round(k.x + 5, k.y + 5, k.w - 10, KB_H - 10, 14, on ? 0xb79cf0 : c, 255);
        char one[2] = {(char)k.code, 0};
        const char *label = k.code == K_SHIFT ? "Shift" : k.code == K_BACK ? "Delete" : k.code == K_SYM ? (sym ? "abc" : "123")
                          : k.code == K_SEND ? "Send" : k.code == K_HIDE ? "Hide" : k.code == ' ' ? "" : one;
        gfx_text(F_UI, k.x + k.w / 2, k.y + KB_H / 2 + 12, CENTER, label, 0xffffff, k.code == K_SEND && busy ? 110 : 255);
    }
}

static int draw(uint64_t now, int force) {
    if (held == K_BACK && now >= repeat_at) {
        press(K_BACK);
        repeat_at = now + 60000;
    }
    int link = plat_link();
    if (link != was_linked) {
        was_linked = link;
        dirty = 1;
        if (!link && busy) {
            busy = 0;
            push('E', "Lost the connection to the PC.");
            set_status("");
        }
    }
    if (force || dirty) nareas = 0;
    else if (!nareas) return 0;
    else {
        gfx_clip(areas[0].x, areas[0].y, areas[0].x + areas[0].w, areas[0].y + areas[0].h);
        nareas--;
        for (int i = 0; i < nareas; i++) areas[i] = areas[i + 1];
    }
    dirty = 0;

    gfx_gradient(0x1a1428, 0x100c1a);
    draw_home_button(255, 0);
    gfx_text(F_DATE, 150, 88, LEFT, "Code", 0xffffff, 255);
    const char *st = !link ? "PC not connected" : status[0] ? status : "Ready";
    gfx_round(310, 58, 18, 18, 9, !link ? 0xe85a5a : busy ? 0xf2b632 : 0x3ddc97, 255);
    gfx_text(F_UI, 342, 79, LEFT, st, 0xcfc6e6, 255);
    if (busy || nlines) {
        gfx_round(1070, 28, 180, 76, 24, busy ? 0xc23b4e : 0x3a3357, down_btn ? 180 : 255);
        gfx_text(F_UI, 1160, 78, CENTER, busy ? "Stop" : "New chat", 0xffffff, 255);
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
    if (keyboard) draw_keyboard();
    return 1;
}

const App code_app = {open, touch, draw};
