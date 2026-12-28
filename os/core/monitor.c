#include "app.h"
#include "gfx.h"
#include "plat.h"

enum { N = 60, STEP_US = 500000 };
static uint8_t cpu[N], mem[N];
static int count;
static Stats st;
static uint64_t next;

static void open(uint64_t now) {
    plat_stats(&st); // starts the first measuring interval
    __builtin_memset(st.cpu, 0, sizeof st.cpu);
    count = 0;
    next = now + STEP_US;
}

static void touch(int type, int x, int y, uint64_t now) { (void)type, (void)x, (void)y, (void)now; }

static char *add(char *p, const char *s) {
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static void graph(int x, int y, int w, int h, const uint8_t *v, uint32_t c) {
    for (int i = 0; i <= 4; i++) gfx_fill(x, y + i * h / 4, w, 1, 0xffffff, 28);
    float dx = (float)w / (N - 1);
    for (int i = 1; i < count; i++) {
        float x0 = x + w - (count - i) * dx, y0 = y + h - v[i - 1] * h / 100.0f, y1 = y + h - v[i] * h / 100.0f;
        int a = (int)x0, b = (int)(x0 + dx);
        for (int k = a; k < b; k++) {
            int top = (int)(y0 + (y1 - y0) * (k - a) / (b - a));
            gfx_fill(k, top, 1, y + h - top, c, 60);
        }
        gfx_line(x0, y0, x0 + dx, y1, 4, c, 255);
    }
}

static void row(int y, const char *label, const char *value) {
    gfx_text(F_UI, 680, y, LEFT, label, 0xb9bfe0, 255);
    gfx_text(F_UI, 1210, y, RIGHT, value, 0xffffff, 255);
}

static int draw(uint64_t now, int force) {
    if (now >= next) {
        next = now + STEP_US;
        plat_stats(&st);
        if (count == N) {
            __builtin_memmove(cpu, cpu + 1, N - 1);
            __builtin_memmove(mem, mem + 1, N - 1);
            count--;
        }
        cpu[count] = st.cpu[0];
        mem[count++] = st.mem_total ? (int)(st.mem_used * 100LL / st.mem_total) : 0;
    } else if (!force) return 0;

    gfx_gradient(0x121a24, 0x0a0f16);
    draw_home_button(255, 0);
    gfx_text(F_DATE, 150, 88, LEFT, "System", 0xffffff, 255);
    char s[48], *p = add(s, "Up ");
    p = put_num(p, st.uptime / 3600, 1);
    p = put_num(add(p, "h "), st.uptime / 60 % 60, 2);
    add(p, "m");
    gfx_text(F_UI, W - 50, 80, RIGHT, s, 0xb9bfe0, 255);

    for (int i = 0; i < 2; i++) {
        int x = 40 + i * 610;
        gfx_round(x, 130, 590, 400, 30, 0xffffff, 16);
        gfx_text(F_UI, x + 30, 186, LEFT, i ? "Memory" : "CPU", 0xb9bfe0, 255);
        int v = i ? (st.mem_total ? (int)(st.mem_used * 100LL / st.mem_total) : 0) : st.cpu[0];
        add(put_num(s, v, 1), "%");
        gfx_text(F_TITLE, x + 30, 290, LEFT, s, 0xffffff, 255);
        if (i) {
            p = put_num(s, st.mem_used / 1024, 1);
            add(put_num(add(p, " of "), st.mem_total / 1024, 1), " MB");
        } else add(put_num(s, st.mhz, 1), " MHz");
        gfx_text(F_UI, x + 560, 186, RIGHT, s, 0xffffff, 255);
        graph(x + 30, 330, 530, 170, i ? mem : cpu, i ? 0x5aa9ff : 0x3ddc97);
    }

    gfx_round(40, 550, 590, 220, 30, 0xffffff, 16);
    for (int i = 0; i < 4; i++) {
        int y = 580 + i * 44, v = st.cpu[i + 1];
        add(put_num(add(s, "Core "), i + 1, 1), "");
        gfx_text(F_SMALL, 70, y + 20, LEFT, s, 0xb9bfe0, 255);
        gfx_round(170, y, 340, 22, 11, 0xffffff, 26);
        if (v > 0) gfx_round(170, y, 22 + 318 * v / 100, 22, 11, 0x3ddc97, 255);
        if (v < 0) add(s, "off");
        else add(put_num(s, v, 1), "%");
        gfx_text(F_SMALL, 600, y + 20, RIGHT, s, 0xffffff, 255);
    }
    gfx_round(650, 550, 590, 220, 30, 0xffffff, 16);
    p = put_num(s, st.disk_free / 1024, 1);
    *p++ = '.';
    add(put_num(p, st.disk_free % 1024 * 10 / 1024, 1), " GB free");
    row(600, "Storage", s);
    p = put_num(s, st.self_mem / 1024, 1);
    *p++ = '.';
    add(put_num(p, st.self_mem % 1024 * 10 / 1024, 1), " MB");
    row(648, "This program", s);
    p = put_num(s, st.self_cpu / 10, 1);
    *p++ = '.';
    add(put_num(p, st.self_cpu % 10, 1), "% of a core");
    row(696, "Its CPU use", s);
    row(744, "PC bridge", plat_link() ? "Connected" : "Not connected");
    return 1;
}

const App monitor_app = {open, touch, draw};
