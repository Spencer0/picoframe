// First pixels: draws straight to fb0 and reads touch, with no Android framework.
// This display ignores page flips (see flipprobe.c), and Android leaves any of the
// three pages showing. So: draw into normal memory, then copy to the live page
// right after each refresh.
// Phase 1: moving colour bars, to measure speed.
// Phase 2: paint with your finger. Exits by itself after argv[1] seconds.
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

int main(int argc, char **argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 30;
    alarm(secs + 5); // hard stop, even if the loop below hangs
    setvbuf(stdout, NULL, _IOLBF, 0);

    int fb = open("/dev/graphics/fb0", O_RDWR);
    int ts = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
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

    // Corner markers show orientation: white = (0,0), red = +x, green = +y.
    rect(0, 0, v.xres, v.yres, rgb(16, 16, 40));
    rect(0, 0, 100, 100, rgb(255, 255, 255));
    rect(700, 0, 100, 100, rgb(255, 0, 0));
    rect(0, 1180, 100, 100, rgb(0, 255, 0));
    present();
    printf("paint phase\n");

    int x = -1, y = -1, touches = 0;
    struct input_event e;
    struct pollfd p = {ts, POLLIN, 0};
    while (now_us() - t0 < (uint64_t)secs * 1000000u) {
        if (poll(&p, 1, 200) <= 0) continue;
        while (read(ts, &e, sizeof e) == sizeof e) {
            if (e.type == EV_ABS && e.code == ABS_MT_POSITION_X) x = e.value;
            if (e.type == EV_ABS && e.code == ABS_MT_POSITION_Y) y = e.value;
            if (e.type == EV_SYN && e.code == SYN_REPORT && x >= 0 && y >= 0) {
                // Touch is landscape (1280x800), the framebuffer portrait. There are two
                // possible rotations: the colour under the finger tells us which is right.
                rect(799 - y - 20, x - 20, 40, 40, rgb(255, 255, 0));  // yellow
                rect(y - 20, 1279 - x - 20, 40, 40, rgb(0, 255, 255)); // cyan
                if (touches++ % 20 == 0) printf("touch %d %d\n", x, y);
            }
        }
        present();
    }
    printf("live page at end %d\n", live_page());
    printf("done, %d touch points\n", touches);
    return 0;
}
