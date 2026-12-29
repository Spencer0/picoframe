// The frame in a window on the PC: the same apps, with the mouse as the finger.
//   F  turn the frame upside down (the picture follows after half a second)
// Speed, touch feel and startup still need the real frame.
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <windowsx.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../core/app.h"
#include "../core/gfx.h"
#include "../core/plat.h"

static char dir[MAX_PATH]; // saves and the bridge key live here
static uint32_t *panel, *view;
static int turned, flipped, touching;

static uint64_t now_us(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (uint64_t)(t.QuadPart / f.QuadPart * 1000000 + t.QuadPart % f.QuadPart * 1000000 / f.QuadPart);
}

void plat_log(const char *s) { puts(s); }

void plat_clock(Clock *c) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    *c = (Clock){t.wYear, t.wMonth - 1, t.wDay, t.wDayOfWeek, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds};
}

int plat_load(const char *name, void *buf, int len) {
    char path[MAX_PATH + 40];
    snprintf(path, sizeof path, "%s/%s.sav", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char *tmp = malloc(len + 1);
    int ok = (int)fread(tmp, 1, len + 1, f) == len;
    if (ok) memcpy(buf, tmp, len);
    free(tmp);
    fclose(f);
    return ok;
}

void plat_save(const char *name, const void *buf, int len) {
    char path[MAX_PATH + 40];
    snprintf(path, sizeof path, "%s/%s.sav", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f || (int)fwrite(buf, 1, len, f) != len) printf("save %s failed\n", name);
    if (f) fclose(f);
}

// The PC's own numbers. Windows gives one CPU figure here, so all four cores show it.
void plat_stats(Stats *s) {
    static uint64_t idle0, all0, self0, t0;
    FILETIME a, b, c, d;
#define T(x) ((uint64_t)(x).dwHighDateTime << 32 | (x).dwLowDateTime)
    GetSystemTimes(&a, &b, &c);
    uint64_t idle = T(a), all = T(b) + T(c);
    int busy = all > all0 ? (int)(100 - (idle - idle0) * 100 / (all - all0)) : 0;
    idle0 = idle, all0 = all;
    MEMORYSTATUSEX m = {.dwLength = sizeof m};
    GlobalMemoryStatusEx(&m);
    PROCESS_MEMORY_COUNTERS p = {.cb = sizeof p};
    GetProcessMemoryInfo(GetCurrentProcess(), &p, sizeof p);
    ULARGE_INTEGER avail = {0}, total = {0};
    GetDiskFreeSpaceExA(dir, &avail, &total, NULL);
    GetProcessTimes(GetCurrentProcess(), &a, &b, &c, &d);
    uint64_t self = (T(c) + T(d)) / 10, t = now_us();
    *s = (Stats){{busy, busy, busy, busy, busy}, (int)(m.ullTotalPhys >> 10),
                 (int)((m.ullTotalPhys - m.ullAvailPhys) >> 10), (int)(p.WorkingSetSize >> 10),
                 (int)(total.QuadPart >> 20), (int)(avail.QuadPart >> 20), 0, (int)(GetTickCount64() / 1000),
                 t0 && t > t0 ? (int)((self - self0) * 1000 / (t - t0)) : 0};
    self0 = self, t0 = t;
}

// The simulator's own bridge: python bridge/bridge.py sim
static SOCKET net = INVALID_SOCKET;
static int linked, net_len;
static char net_buf[8192];

static void net_close(void) {
    closesocket(net);
    net = INVALID_SOCKET;
    linked = net_len = 0;
}

const char *plat_kept(void) { return "This version is stored."; }
int plat_smooth(int on) { (void)on; return 0; }
const char *plat_wifi(int look) { (void)look; return 0; }
int plat_nets(Net *out, int max) { (void)out, (void)max; return 0; }
const char *plat_network(int *joined) { return *joined = 0, ""; }
void plat_join(const char *name, const char *password) { (void)name, (void)password; }
int plat_open(const char *name, int port) { (void)name, (void)port; return -1; }
int plat_state(int call) { (void)call; return CALL_FAILED; }
int plat_write(int call, const void *p, int n) { (void)call, (void)p, (void)n; return 0; }
int plat_read(int call, void *p, int n) { (void)call, (void)p, (void)n; return 0; }
void plat_close(int call) { (void)call; }
const char *plat_run(const void *system, int n) { (void)system, (void)n; return "Not on this system."; }
uint32_t plat_utc(void) { return 0; }
void plat_zone(int ahead) { (void)ahead; }
void plat_random(void *out, int n) { while (n--) ((char *)out)[n] = 0; } // nothing here needs them: there are no connections
int plat_link(void) { return linked; }

int plat_send(const char *line) {
    char b[1200];
    int n = snprintf(b, sizeof b, "%s\n", line);
    if (!linked || n >= (int)sizeof b) return 0;
    if (send(net, b, n, 0) == n) return 1;
    net_close();
    return 0;
}

static void net_poll(void) {
    static uint64_t next;
    if (net == INVALID_SOCKET) {
        char path[MAX_PATH + 40], key[80] = "", hello[100];
        if (now_us() < next) return;
        next = now_us() + 2000000;
        // The bridge removes this file when it stops. Connecting to nothing would stall the window.
        snprintf(path, sizeof path, "%s/bridge.key", dir);
        FILE *f = fopen(path, "r");
        if (!f) return;
        char *got = fgets(key, sizeof key, f);
        fclose(f);
        if (!got) return;
        key[strcspn(key, "\r\n")] = 0;
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(7778), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        net = socket(AF_INET, SOCK_STREAM, 0);
        int n = snprintf(hello, sizeof hello, "KEY %s\n", key);
        if (connect(net, (struct sockaddr *)&a, sizeof a) || send(net, hello, n, 0) != n) {
            net_close();
            return;
        }
        u_long on = 1;
        ioctlsocket(net, FIONBIO, &on);
    }
    int n = recv(net, net_buf + net_len, sizeof net_buf - 1 - net_len, 0);
    if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK) return;
    if (n <= 0) {
        net_close();
        return;
    }
    net_len += n;
    net_buf[net_len] = 0;
    char *s = net_buf, *e;
    for (; (e = strchr(s, '\n')); s = e + 1) {
        *e = 0;
        if (!strcmp(s, "OK")) linked = 1;
        else if (strncmp(s, "TM ", 3)) app_line(s); // Windows keeps its own time
    }
    net_len -= (int)(s - net_buf);
    memmove(net_buf, s, net_len);
    if (net_len == sizeof net_buf - 1) net_len = 0;
}

static void paint(HWND w, HDC dc) {
    // Panel memory to the way you see it, from where you sit.
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int px = turned ? W - 1 - x : x, py = turned ? H - 1 - y : y;
            view[y * W + x] = panel[(W - 1 - px) * H + py];
        }
    RECT r;
    GetClientRect(w, &r);
    BITMAPINFO b = {.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB, 0, 0, 0, 0, 0}};
    SetStretchBltMode(dc, HALFTONE);
    StretchDIBits(dc, 0, 0, r.right, r.bottom, 0, 0, W, H, view, &b, DIB_RGB_COLORS, SRCCOPY);
}

static void touch(HWND w, int type, LPARAM l) {
    RECT r;
    GetClientRect(w, &r);
    if (!r.right || !r.bottom) return;
    int x = GET_X_LPARAM(l) * W / r.right, y = GET_Y_LPARAM(l) * H / r.bottom;
    x = x < 0 ? 0 : x >= W ? W - 1 : x;
    y = y < 0 ? 0 : y >= H ? H - 1 : y;
    if (turned != flipped) x = W - 1 - x, y = H - 1 - y;
    app_touch(type, x, y, now_us());
}

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM p, LPARAM l) {
    if (m == WM_LBUTTONDOWN) SetCapture(w), touching = 1, touch(w, DOWN, l);
    else if (m == WM_MOUSEMOVE && touching) touch(w, MOVE, l);
    else if (m == WM_LBUTTONUP && touching) touching = 0, touch(w, UP, l), ReleaseCapture();
    else if (m == WM_KEYDOWN && p == 'F' && !(l & 1 << 30)) turned = !turned, InvalidateRect(w, NULL, 0);
    else if (m == WM_PAINT) {
        PAINTSTRUCT s;
        paint(w, BeginPaint(w, &s));
        EndPaint(w, &s);
    } else if (m == WM_DESTROY) PostQuitMessage(0);
    else return DefWindowProcA(w, m, p, l);
    return 0;
}

int main(int argc, char **argv) {
    snprintf(dir, sizeof dir, "%s", argc > 1 ? argv[1] : ".");
    int which = HOME;
    for (int i = 0; i < APPS; i++)
        if (argc > 2 && !strcmp(argv[2], app_names[i])) which = i;
    gfx_px = calloc(W * H, 4), panel = calloc(W * H, 4), view = calloc(W * H, 4);
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SetProcessDPIAware();

    WNDCLASSA c = {.lpfnWndProc = proc, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "frameos",
                   .hCursor = LoadCursorA(NULL, (LPCSTR)IDC_HAND)};
    RegisterClassA(&c);
    RECT work, r = {0, 0, W, H};
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &work, 0);
    while (r.right > (work.right - work.left) * 9 / 10 || r.bottom > (work.bottom - work.top) * 9 / 10)
        r.right = r.right * 9 / 10, r.bottom = r.right * H / W;
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, 0);
    HWND w = CreateWindowA("frameos", "Frame simulator (F turns it over)", WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT,
                           CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, c.hInstance, NULL);
    app_start(which, now_us());
    for (;;) {
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) return 0;
            DispatchMessageA(&m);
        }
        net_poll();
        uint64_t t = now_us();
        if (!touching) flipped = app_tilt(turned ? -900 : 900, t);
        if (app_draw(t)) {
            gfx_copy(panel, flipped);
            InvalidateRect(w, NULL, 0);
            UpdateWindow(w);
        }
        Sleep(15); // the frame draws about 34 times a second
    }
}
