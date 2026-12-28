// First pixels: draws straight to fb0 and reads touch, with no Android framework.
// This display ignores page flips (see flipprobe.c), and Android leaves any of the
// three pages showing. So: draw into normal memory, then copy to the live page
// right after each refresh.
// Phase 1: moving colour bars, to measure speed.
// Phase 2: tap four white squares, which works out how touch maps to the screen.
// argv[1] is how many seconds to wait for the taps.
// Phase 3: paint with your finger using that mapping, for 30 seconds.
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/input.h>

// FBIO_WAITFORVSYNC returns success here but does not wait. Rockchip's driver
// signals each refresh through a sysfs file instead, once this ioctl enables it.
#define RK_FBIOSET_VSYNC_ENABLE 0x4629

// Android's static libc refuses to start unless the thread-local segment is
// aligned to at least 32 bytes. This forces that. Build with -fno-emulated-tls.
__attribute__((used)) static _Thread_local _Alignas(64) char tls_align = 1;

static uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + t.tv_nsec / 1000;
}

static uint8_t *mem;   // all three framebuffer pages
static uint32_t *back; // what we draw into
static struct fb_var_screeninfo v;
static struct fb_fix_screeninfo f;

static uint32_t rgb(int r, int g, int b) {
    uint32_t a = v.transp.length ? 0xffu << v.transp.offset : 0;
    return a | (uint32_t)r << v.red.offset | (uint32_t)g << v.green.offset | (uint32_t)b << v.blue.offset;
}

static void rect(int x, int y, int w, int h, uint32_t c) {
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > (int)v.xres) x1 = v.xres;
    if (y1 > (int)v.yres) y1 = v.yres;
    for (int j = y; j < y1; j++) {
        uint32_t *p = back + j * v.xres;
        for (int i = x; i < x1; i++) p[i] = c;
    }
}

// Which page the display controller is really showing, or -1.
static int live_page(void) {
    char b[2048];
    int fd = open("/sys/class/graphics/fb0/disp_info", O_RDONLY);
    int n = fd < 0 ? 0 : read(fd, b, sizeof b - 1);
    if (fd >= 0) close(fd);
    b[n > 0 ? n : 0] = 0;
    char *p = strstr(b, "YRGB buffer addr:");
    if (!p) return -1;
    uint32_t off = strtoul(p + 17, NULL, 16) - (uint32_t)f.smem_start, size = f.line_length * v.yres;
    return off % size || off / size > 2 ? -1 : (int)(off / size);
}

static int vsync_fd = -1;

static int wait_vsync(void) {
    char b[32];
    struct pollfd p = {vsync_fd, POLLPRI | POLLERR, 0};
    int r = poll(&p, 1, 100);
    lseek(vsync_fd, 0, SEEK_SET);
    if (read(vsync_fd, b, sizeof b) < 0) return -1;
    return r > 0 ? 0 : -1;
}

static int live, sync_miss;
static uint64_t copy_us, copy_max;

static void present(void) {
    if (wait_vsync()) sync_miss++;
    uint64_t a = now_us();
    memcpy(mem + (size_t)live * v.yres * f.line_length, back, (size_t)v.yres * f.line_length);
    a = now_us() - a;
    copy_us += a;
    if (a > copy_max) copy_max = a;
}

static int ts, tx = -1, ty = -1;

// Reads pending touch data for up to `ms`. Returns 1 if a new position arrived.
static int touch(int ms) {
    struct pollfd p = {ts, POLLIN, 0};
    struct input_event e;
    int got = 0;
    if (poll(&p, 1, ms) <= 0) return 0;
    while (read(ts, &e, sizeof e) == sizeof e) {
        if (e.type != EV_ABS) continue;
        if (e.code == ABS_MT_POSITION_X) tx = e.value, got = 1;
        if (e.code == ABS_MT_POSITION_Y) ty = e.value, got = 1;
    }
    return got && tx >= 0 && ty >= 0;
}

// Least-squares fit of out = c[0]*x + c[1]*y + c[2] over n points.
static int fit(int n, const int *x, const int *y, const int *out, double c[3]) {
    double m[3][4] = {{0}};
    for (int i = 0; i < n; i++) {
        double r[4] = {x[i], y[i], 1, out[i]};
        for (int a = 0; a < 3; a++)
            for (int b = 0; b < 4; b++) m[a][b] += r[a] * r[b];
    }
    for (int k = 0; k < 3; k++) {
        int best = k;
        for (int i = k + 1; i < 3; i++)
            if (m[i][k] * m[i][k] > m[best][k] * m[best][k]) best = i;
        for (int b = 0; b < 4; b++) {
            double t = m[k][b];
            m[k][b] = m[best][b];
            m[best][b] = t;
        }
        if (m[k][k] < 1e-6 && m[k][k] > -1e-6) return -1;
        for (int i = 0; i < 3; i++) {
            if (i == k) continue;
            double q = m[i][k] / m[k][k];
            for (int b = 0; b < 4; b++) m[i][b] -= q * m[k][b];
        }
    }
    for (int k = 0; k < 3; k++) c[k] = m[k][3] / m[k][k];
    return 0;
}

int main(int argc, char **argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 30;
    alarm(secs + 45); // hard stop, even if the loop below hangs
    setvbuf(stdout, NULL, _IOLBF, 0);

    int fb = open("/dev/graphics/fb0", O_RDWR);
    ts = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
    if (fb < 0 || ts < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &f)) {
        perror("open");
        return 1;
    }
    printf("fb %ux%u virt %u bpp %u stride %u len %u R@%u G@%u B@%u A@%u/%u\n", v.xres, v.yres,
           v.yres_virtual, v.bits_per_pixel, f.line_length, f.smem_len, v.red.offset, v.green.offset,
           v.blue.offset, v.transp.offset, v.transp.length);

    struct input_absinfo ax = {0}, ay = {0};
    ioctl(ts, EVIOCGABS(ABS_MT_POSITION_X), &ax);
    ioctl(ts, EVIOCGABS(ABS_MT_POSITION_Y), &ay);
    printf("touch range x %d..%d y %d..%d\n", ax.minimum, ax.maximum, ay.minimum, ay.maximum);

    size_t need = (size_t)f.line_length * v.yres * 3;
    if (v.bits_per_pixel != 32 || v.yres_virtual < v.yres * 3 || f.line_length != v.xres * 4 || f.smem_len < need) {
        printf("unexpected framebuffer layout, stopping\n");
        return 1;
    }
    mem = mmap(NULL, need, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (mem == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    back = malloc(v.yres * f.line_length);
    live = live_page();
    printf("live page %d\n", live);
    if (!back || live < 0) return 1;
    if (ioctl(fb, FBIOBLANK, FB_BLANK_UNBLANK)) printf("unblank: %s\n", strerror(errno));

    int on = 1;
    if (ioctl(fb, RK_FBIOSET_VSYNC_ENABLE, &on)) printf("vsync enable: %s\n", strerror(errno));
    vsync_fd = open("/sys/class/graphics/fb0/vsync", O_RDONLY);
    if (vsync_fd < 0) printf("vsync file: %s\n", strerror(errno));

    uint32_t bars[8] = {rgb(255, 255, 255), rgb(255, 255, 0), rgb(0, 255, 255), rgb(0, 255, 0),
                        rgb(255, 0, 255),   rgb(255, 0, 0),   rgb(0, 0, 255),   rgb(20, 20, 20)};
    uint64_t t0 = now_us(), draw = 0;
    int frames = 0;
    while (now_us() - t0 < 5000000) {
        uint64_t a = now_us();
        for (int i = 0; i < 8; i++) rect(0, i * 160, 800, 160, bars[i]);
        rect(0, (frames * 8) % 1280, 800, 24, rgb(255, 128, 0));
        draw += now_us() - a;
        present();
        frames++;
    }
    double el = (now_us() - t0) / 1e6;
    printf("bars: %d frames in %.2fs = %.1f fps, draw %.1f ms, copy %.1f ms avg %.1f max, vsync timeouts %d\n",
           frames, el, frames / el, draw / 1000.0 / frames, copy_us / 1000.0 / frames, copy_max / 1000.0,
           sync_miss);

    static const int sx[4] = {150, 650, 650, 150}, sy[4] = {200, 200, 1080, 1080};
    uint64_t end = t0 + (uint64_t)secs * 1000000u;
    int rx[4], ry[4], n = 0;
    while (touch(0)) {}
again:
    printf("calibration\n");
    while (n < 4 && now_us() < end) {
        rect(0, 0, v.xres, v.yres, rgb(16, 16, 40));
        rect(sx[n] - 45, sy[n] - 45, 90, 90, rgb(255, 255, 255));
        rect(sx[n] - 8, sy[n] - 8, 16, 16, rgb(255, 0, 0));
        present();
        while (!touch(200))
            if (now_us() >= end) break;
        if (now_us() >= end) break;
        while (touch(300)) {} // until the finger lifts or stops moving
        rx[n] = tx;
        ry[n] = ty;
        printf("target %d,%d raw %d,%d\n", sx[n], sy[n], tx, ty);
        n++;
        rect(0, 0, v.xres, v.yres, rgb(0, 90, 0)); // green flash: got it
        present();
        for (int quiet = 0; quiet < 2;) quiet = touch(300) ? 0 : quiet + 1;
    }
    double cx[3], cy[3];
    if (n < 4) {
        printf("calibration incomplete, %d taps\n", n);
        return 2;
    }
    int worst = fit(4, rx, ry, sx, cx) || fit(4, rx, ry, sy, cy) ? 9999 : 0;
    for (int i = 0; i < 4 && worst < 9999; i++) {
        int dx = (int)(cx[0] * rx[i] + cx[1] * ry[i] + cx[2]) - sx[i];
        int dy = (int)(cy[0] * rx[i] + cy[1] * ry[i] + cy[2]) - sy[i];
        if (abs(dx) > worst) worst = abs(dx);
        if (abs(dy) > worst) worst = abs(dy);
    }
    if (worst > 40) { // the taps were not on the squares: red flash, start over
        printf("taps do not fit, worst error %d px, trying again\n", worst);
        rect(0, 0, v.xres, v.yres, rgb(160, 0, 0));
        present();
        for (int quiet = 0; quiet < 4;) quiet = touch(300) ? 0 : quiet + 1;
        n = 0;
        goto again;
    }
    printf("fbx = %.4f*x + %.4f*y + %.1f\nfby = %.4f*x + %.4f*y + %.1f\nworst error %d px\n", cx[0], cx[1],
           cx[2], cy[0], cy[1], cy[2], worst);

    rect(0, 0, v.xres, v.yres, rgb(16, 16, 40));
    present();
    printf("paint phase\n");
    int touches = 0;
    end = now_us() + 30000000u;
    while (now_us() < end) {
        if (!touch(200)) continue;
        int px = (int)(cx[0] * tx + cx[1] * ty + cx[2]), py = (int)(cy[0] * tx + cy[1] * ty + cy[2]);
        rect(px - 20, py - 20, 40, 40, bars[(touches++ / 15) % 7]);
        present();
    }
    printf("live page at end %d\ndone, %d touch points\n", live_page(), touches);
    return 0;
}
