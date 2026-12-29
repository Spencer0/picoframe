// The on-screen keyboard, for any app that needs text.
#include "app.h"
#include "gfx.h"

enum { KB_H = 90, KEYS = 48 };
typedef struct { int x, y, w, code; } Key;
static Key keys[KEYS];
static int nkeys, held = -1, shift, sym;
static uint64_t repeat_at;

static void key(int x, int row, int w, int code) { keys[nkeys++] = (Key){x, KB_Y + row * KB_H, w, code}; }

static void layout(void) { // every character a password can have is on one of the pages
    static const char *const rows[3][3] = {{"qwertyuiop", "asdfghjkl", "zxcvbnm"}, {"1234567890", "@#$%&-+()", "*\"':;!?"},
                                           {"[]{}<>^=|~", "`\\_/@#$%&", "*\"':;!?"}};
    nkeys = 0;
    for (int r = 0; r < 3; r++) {
        const char *s = rows[sym ? 1 + shift : 0][r];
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

static void show(int i) { redraw(keys[i].x, keys[i].y, keys[i].w, KB_H); }

void keys_reset(void) { held = -1, shift = sym = 0; }

int keys_down(int x, int y, uint64_t now) {
    held = -1;
    layout();
    for (int i = 0; i < nkeys; i++) if (hits(x, y, keys[i].x, keys[i].y, keys[i].w, KB_H)) held = i;
    if (held < 0) return 0;
    int code = keys[held].code, was = shift;
    repeat_at = now + 450000;
    show(held); // at once; the rest may take a little longer
    if (code == K_SHIFT) shift = !shift;
    else if (code == K_SYM) sym = !sym, shift = 0;
    else if (code >= 32 && !sym) shift = 0;
    if (code == K_SYM || shift != was) redraw(0, KB_Y - 6, W, H - KB_Y + 6);
    return code;
}

void keys_up(void) {
    if (held >= 0) show(held);
    held = -1;
}

int keys_repeat(uint64_t now) {
    if (held < 0 || keys[held].code != K_BACK || now < repeat_at) return 0;
    repeat_at = now + 60000;
    return 1;
}

void keys_draw(const char *send, const char *hide, uint32_t color, uint32_t lit, int dim) {
    layout();
    gfx_fill(0, KB_Y - 6, W, H - KB_Y + 6, 0x0c0a14, 255);
    for (int i = 0; i < nkeys; i++) {
        Key k = keys[i];
        if (k.x >= gfx_right || k.x + k.w <= gfx_left || k.y >= gfx_bottom || k.y + KB_H <= gfx_top) continue;
        int special = k.code < 32, on = i == held || (k.code == K_SHIFT && shift);
        uint32_t c = k.code == K_SEND ? color : special ? 0x2a2440 : 0x3a3357;
        gfx_round(k.x + 5, k.y + 5, k.w - 10, KB_H - 10, 14, on ? lit : c, 255);
        char one[2] = {(char)k.code, 0};
        const char *label = k.code == K_SHIFT ? (sym ? "[ ]" : "Shift") : k.code == K_BACK ? "Delete" : k.code == K_SYM ? (sym ? "abc" : "123")
                          : k.code == K_SEND ? send : k.code == K_HIDE ? hide : k.code == ' ' ? "" : one;
        gfx_text(F_UI, k.x + k.w / 2, k.y + KB_H / 2 + 12, CENTER, label, 0xffffff, k.code == K_SEND && dim ? 110 : 255);
    }
}
