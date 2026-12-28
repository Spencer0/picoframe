// The frame: vendor Linux kernel, Android paused. See README.md for why it draws
// off-screen and copies, and why vsync comes from a sysfs file.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include "../core/app.h"
#include "../core/gfx.h"
#include "../core/plat.h"

#define DIR_ "/data/local/tmp/fr/"
#define RK_FBIOSET_VSYNC_ENABLE 0x4629
enum { BYTES = W * H * 4 };

// Android's static libc needs this alignment. Build with -fno-emulated-tls.
__attribute__((used)) static _Thread_local _Alignas(64) char tls_align = 1;

static volatile sig_atomic_t want_shot;

static uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + t.tv_nsec / 1000;
}

void plat_log(const char *s) { puts(s); }

void plat_clock(Clock *c) {
    struct timespec t;
    struct tm m;
    clock_gettime(CLOCK_REALTIME, &t);
    localtime_r(&t.tv_sec, &m);
    *c = (Clock){m.tm_year + 1900, m.tm_mon, m.tm_mday, m.tm_wday, m.tm_hour, m.tm_min, m.tm_sec,
                 (int)(t.tv_nsec / 1000000)};
}

int plat_load(const char *name, void *buf, int len) {
    char path[128];
    snprintf(path, sizeof path, DIR_ "%s.sav", name);
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    char *tmp = malloc(len + 1);
    int ok = read(fd, tmp, len + 1) == len;
    if (ok) memcpy(buf, tmp, len);
    free(tmp);
    close(fd);
    return ok;
}

// Write a new file and rename it, so a power cut leaves the old save or the new one.
void plat_save(const char *name, const void *buf, int len) {
    char path[128], tmp[136];
    snprintf(path, sizeof path, DIR_ "%s.sav", name);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        printf("save %s failed: %s\n", name, strerror(errno));
        return;
    }
    int ok = write(fd, buf, len) == len;
    close(fd);
    // Not rename(): the static libc uses renameat2, which this 3.10 kernel lacks.
    if (!ok || syscall(SYS_renameat, AT_FDCWD, tmp, AT_FDCWD, path)) printf("save %s failed: %s\n", name, strerror(errno));
}

static void on_crash(int sig, siginfo_t *si, void *uc) {
    char s[160];
    mcontext_t *m = &((ucontext_t *)uc)->uc_mcontext;
    int n = snprintf(s, sizeof s, "CRASH signal %d address %p pc %#lx lr %#lx\n", sig, si->si_addr,
                     (unsigned long)m->arm_pc, (unsigned long)m->arm_lr);
    write(1, s, n);
    _exit(128 + sig);
}

static void on_usr1(int sig) {
    (void)sig;
    want_shot = 1;
}

// Follows one finger, in landscape coordinates. The panel tags fingers with slots.
static int ts, slot, finger = -1, raw_x, raw_y, began, moved, ended;

static void emit(int type) {
    int x = W - 1 - raw_y * W / 800, y = raw_x * H / 1280;
    x = x < 0 ? 0 : x >= W ? W - 1 : x;
    y = y < 0 ? 0 : y >= H ? H - 1 : y;
    if (type != MOVE) printf("%s %d,%d\n", type == DOWN ? "down" : "up", x, y);
    app_touch(type, x, y, now_us());
}

static void read_touch(void) {
    struct input_event e;
    while (read(ts, &e, sizeof e) == sizeof e) {
        if (e.type == EV_ABS && e.code == ABS_MT_SLOT) slot = e.value;
        else if (e.type == EV_ABS && e.code == ABS_MT_TRACKING_ID) {
            if (e.value >= 0 && finger < 0) finger = slot, began = 1;
            else if (e.value < 0 && slot == finger) ended = 1;
        } else if (e.type == EV_ABS && slot == finger) {
            if (e.code == ABS_MT_POSITION_X) raw_x = e.value, moved = 1;
            if (e.code == ABS_MT_POSITION_Y) raw_y = e.value, moved = 1;
        } else if (e.type == EV_SYN && e.code == SYN_REPORT && finger >= 0) {
            if (began) emit(DOWN);
            else if (moved && !ended) emit(MOVE);
            if (ended) {
                emit(UP);
                finger = -1;
            }
            began = moved = ended = 0;
        }
    }
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    struct sigaction sa = {.sa_sigaction = on_crash, .sa_flags = SA_SIGINFO};
    for (int i = 0; i < 4; i++) sigaction((int[]){SIGSEGV, SIGBUS, SIGILL, SIGFPE}[i], &sa, NULL);
    signal(SIGUSR1, on_usr1);

    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fb = open("/dev/graphics/fb0", O_RDWR);
    ts = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
    if (fb < 0 || ts < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &f)) {
        perror("open");
        return 1;
    }
    if (v.xres != H || v.yres != W || v.bits_per_pixel != 32 || f.line_length != H * 4 || f.smem_len < 3 * BYTES) {
        puts("unexpected framebuffer layout");
        return 1;
    }
    char info[2048];
    int fd = open("/sys/class/graphics/fb0/disp_info", O_RDONLY), n = read(fd, info, sizeof info - 1);
    close(fd);
    info[n > 0 ? n : 0] = 0;
    char *p = strstr(info, "YRGB buffer addr:");
    uint32_t off = p ? strtoul(p + 17, NULL, 16) - (uint32_t)f.smem_start : 1;
    if (off % BYTES || off / BYTES > 2) {
        puts("cannot tell which page is showing");
        return 1;
    }
    uint8_t *mem = mmap(NULL, 3 * BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    gfx_px = malloc(BYTES);
    if (mem == MAP_FAILED || !gfx_px) return 1;
    ioctl(fb, FBIOBLANK, FB_BLANK_UNBLANK);
    int on = 1;
    ioctl(fb, RK_FBIOSET_VSYNC_ENABLE, &on);
    struct pollfd vs = {open("/sys/class/graphics/fb0/vsync", O_RDONLY), POLLPRI | POLLERR, 0};

    struct input_absinfo a = {0};
    if (!ioctl(ts, EVIOCGABS(ABS_MT_SLOT), &a)) slot = a.value;

    int which = argc > 1 && !strcmp(argv[1], "clock") ? CLOCK : argc > 1 && !strcmp(argv[1], "2048") ? G2048 : HOME;
    app_start(which, now_us());
    puts("running");

    uint64_t stat = now_us(), draw_sum = 0, draw_max = 0, copy_max = 0;
    int drawn = 0, loops = 0, late = 0;
    for (;;) {
        read_touch();
        uint64_t t0 = now_us();
        int drew = app_draw(t0);
        uint64_t t1 = now_us();
        char b[32];
        if (poll(&vs, 1, 100) <= 0) late++;
        lseek(vs.fd, 0, SEEK_SET);
        read(vs.fd, b, sizeof b);
        if (drew) {
            uint64_t c = now_us();
            // Columns are stored right to left, so this is everything from gfx_left on.
            memcpy(mem + off, gfx_px, (size_t)(W - gfx_left) * H * 4);
            c = now_us() - c;
            if (c > copy_max) copy_max = c;
            t1 -= t0;
            draw_sum += t1;
            if (t1 > draw_max) draw_max = t1;
            drawn++;
        }
        loops++;
        if (want_shot) {
            want_shot = 0;
            int s = open(DIR_ "shot.raw", O_WRONLY | O_CREAT | O_TRUNC, 0644);
            write(s, gfx_px, BYTES);
            close(s);
        }
        if (now_us() - stat > 10000000) {
            printf("%d refreshes, %d drawn, draw %.1f ms avg %.1f max, copy %.1f max, vsync timeouts %d\n", loops,
                   drawn, drawn ? draw_sum / 1000.0 / drawn : 0, draw_max / 1000.0, copy_max / 1000.0, late);
            stat = now_us();
            draw_sum = draw_max = copy_max = 0;
            drawn = loops = late = 0;
        }
    }
}
