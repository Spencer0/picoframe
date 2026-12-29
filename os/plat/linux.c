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
#include <netinet/in.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <sys/time.h>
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

// The PC sends its distance from UTC, so there are no time zone files to depend on.
static struct { int64_t time; int32_t zone, zone_set; } saved_time;

void plat_clock(Clock *c) {
    struct timespec t;
    struct tm m;
    clock_gettime(CLOCK_REALTIME, &t);
    time_t local = t.tv_sec + saved_time.zone;
    if (saved_time.zone_set) gmtime_r(&local, &m);
    else localtime_r(&t.tv_sec, &m);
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

static int read_file(const char *path, char *buf, int size) {
    int fd = open(path, O_RDONLY), n = fd < 0 ? -1 : read(fd, buf, size - 1);
    if (fd >= 0) close(fd);
    buf[n > 0 ? n : 0] = 0;
    return n;
}

static int meminfo(const char *s, const char *name) {
    const char *p = strstr(s, name);
    return p ? atoi(p + strlen(name)) : 0;
}

void plat_stats(Stats *s) {
    static unsigned long long busy0[5], all0[5];
    static uint64_t self0, t0;
    static char b[8192];
    memset(s, 0, sizeof *s);
    for (int i = 0; i < 5; i++) s->cpu[i] = -1;
    read_file("/proc/stat", b, sizeof b);
    for (char *p = b; p && !strncmp(p, "cpu", 3); p = strchr(p, '\n'), p = p ? p + 1 : p) {
        int i = p[3] == ' ' ? 0 : atoi(p + 3) + 1;
        unsigned long long v[8] = {0}, all = 0;
        sscanf(p + (i ? 4 : 3), "%llu %llu %llu %llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7);
        for (int k = 0; k < 8; k++) all += v[k];
        if (i < 0 || i > 4) continue;
        unsigned long long busy = all - v[3] - v[4]; // not idle and not waiting for storage
        s->cpu[i] = all > all0[i] && busy >= busy0[i] ? (int)((busy - busy0[i]) * 100 / (all - all0[i])) : 0;
        if (s->cpu[i] > 100) s->cpu[i] = 100;
        busy0[i] = busy, all0[i] = all;
    }
    read_file("/proc/meminfo", b, sizeof b);
    s->mem_total = meminfo(b, "MemTotal:");
    s->mem_used = s->mem_total - meminfo(b, "MemFree:") - meminfo(b, "Buffers:") - meminfo(b, "\nCached:");
    read_file("/proc/self/statm", b, sizeof b);
    int pages = 0;
    sscanf(b, "%*d %d", &pages);
    s->self_mem = pages * 4;
    read_file("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", b, sizeof b);
    s->mhz = atoi(b) / 1000;
    read_file("/proc/uptime", b, sizeof b);
    s->uptime = atoi(b);
    struct statvfs v;
    if (!statvfs("/data", &v)) {
        s->disk_total = (int)((uint64_t)v.f_blocks * v.f_frsize >> 20);
        s->disk_free = (int)((uint64_t)v.f_bavail * v.f_frsize >> 20);
    }
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    uint64_t self = (r.ru_utime.tv_sec + r.ru_stime.tv_sec) * 1000000ull + r.ru_utime.tv_usec + r.ru_stime.tv_usec;
    uint64_t t = now_us();
    if (t0 && t > t0) s->self_cpu = (int)((self - self0) * 1000 / (t - t0));
    self0 = self, t0 = t;
}

// The PC bridge, reached through "adb reverse" on this port. Never blocks. adb
// accepts connections even with no bridge running, so only its "OK" counts.
static int net = -1, linked, net_len;
static char net_buf[8192];
static uint64_t net_next;

static void net_close(void) {
    if (linked) puts("bridge disconnected");
    close(net);
    net = -1;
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
    if (send(net, b, n, MSG_NOSIGNAL) == n) return 1;
    net_close();
    return 0;
}

// No clock chip, so remember the time across restarts. It runs slow by the time
// spent switched off, until the bridge or Android corrects it.
static void keep_time(uint64_t t) {
    static uint64_t next;
    if (t < next) return;
    int64_t now = time(NULL);
    if (!next && plat_load("time", &saved_time, sizeof saved_time) && saved_time.time > now) {
        struct timeval v = {(time_t)saved_time.time, 0};
        if (!settimeofday(&v, NULL)) puts("clock set from the last known time");
        now = saved_time.time;
    }
    next = t + 60000000;
    if (now > 1700000000) saved_time.time = now, plat_save("time", &saved_time, sizeof saved_time);
}

static void net_line(char *s) {
    if (!strcmp(s, "OK")) {
        linked = 1;
        puts("bridge connected");
    } else if (!strncmp(s, "TM ", 3)) {
        // Without Android nothing else sets the clock.
        char *end;
        struct timeval t = {strtol(s + 3, &end, 10), 0};
        long zone = strtol(end, &end, 10);
        if (zone > -86400 && zone < 86400) {
            if (!saved_time.zone_set || saved_time.zone != zone) app_redraw();
            saved_time.zone = zone, saved_time.zone_set = 1;
        }
        long off = t.tv_sec - time(NULL);
        if (t.tv_sec > 1700000000 && (off > 2 || off < -2) && !settimeofday(&t, NULL)) printf("clock moved by %ld s\n", off);
    } else app_line(s);
}

static void net_poll(void) {
    uint64_t t = now_us();
    if (net < 0) {
        char key[80];
        if (t < net_next) return;
        net_next = t + 2000000;
        if (read_file(DIR_ "bridge.key", key, sizeof key) <= 0) return;
        key[strcspn(key, "\r\n")] = 0;
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(7777), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        net = socket(AF_INET, SOCK_STREAM, 0);
        if (net < 0) return;
        char hello[100];
        int n = snprintf(hello, sizeof hello, "KEY %s\n", key);
        // Connecting to this same machine answers at once, so it may block here.
        if (connect(net, (struct sockaddr *)&a, sizeof a) || send(net, hello, n, MSG_NOSIGNAL) != n) return net_close();
        fcntl(net, F_SETFL, O_NONBLOCK);
    }
    int n = recv(net, net_buf + net_len, sizeof net_buf - 1 - net_len, 0);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) return net_close();
    if (n < 0) return;
    net_len += n;
    net_buf[net_len] = 0;
    char *s = net_buf, *e;
    while ((e = strchr(s, '\n'))) {
        *e = 0;
        net_line(s);
        s = e + 1;
    }
    net_len -= s - net_buf;
    memmove(net_buf, s, net_len);
    if (net_len == sizeof net_buf - 1) net_len = 0; // a line that long is not ours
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

// The motion sensor. Its Y axis reads about -1000000 when the frame stands the right way up.
static int tilt_fd, tilt_y, tilt_seen, tilt_sign = 1, flipped;

static void read_tilt(uint64_t now) {
    // Android normally switches the sensor on. If it stays silent, do it ourselves.
    static uint64_t first;
    static int asked;
    if (!first) first = now;
    if (!tilt_seen && !asked && now - first > 1000000) {
        asked = 1;
        int fd = open("/dev/mma8452_daemon", O_RDWR);
        printf("starting the motion sensor: %s\n", fd < 0 || ioctl(fd, _IO('a', 3)) ? strerror(errno) : "ok");
        if (fd >= 0) close(fd);
    }
    struct input_event e[16];
    int n;
    while ((n = read(tilt_fd, e, sizeof e)) > 0)
        for (int i = 0; i < n / (int)sizeof *e; i++)
            if (e[i].type == EV_ABS && e[i].code == ABS_Y) tilt_y = e[i].value, tilt_seen = 1;
    if (!tilt_seen || finger >= 0) return; // never turn under a finger
    int f = app_tilt(-tilt_y / 1000 * tilt_sign, now);
    if (f != flipped) printf("screen turned %s\n", f ? "upside down" : "upright");
    flipped = f;
}

// Input numbers depend on driver order, so find the sensor by name.
static int open_input(const char *name) {
    for (int i = 0; i < 10; i++) {
        char path[32], got[64] = "";
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof got - 1), got);
        if (!strcmp(got, name)) return fd;
        close(fd);
    }
    return -1;
}

static void emit(int type) {
    int x = W - 1 - raw_y * W / 800, y = raw_x * H / 1280;
    x = x < 0 ? 0 : x >= W ? W - 1 : x;
    y = y < 0 ? 0 : y >= H ? H - 1 : y;
    if (flipped) x = W - 1 - x, y = H - 1 - y;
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

// Byte offset of the page the panel is showing, or -1.
static int live_page(uint32_t start) {
    char info[2048];
    read_file("/sys/class/graphics/fb0/disp_info", info, sizeof info);
    char *p = strstr(info, "YRGB buffer addr:");
    uint32_t off = p ? (uint32_t)strtoul(p + 17, NULL, 16) - start : 1;
    return off % BYTES || off / BYTES > 2 ? -1 : (int)off;
}

static void backlight(const char *level) {
    int b = open("/sys/class/backlight/rk28_bl/brightness", O_WRONLY);
    if (b < 0 || write(b, level, strlen(level)) < 0) perror("backlight");
    if (b >= 0) close(b);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IOLBF, 0);
    struct sigaction sa = {.sa_sigaction = on_crash, .sa_flags = SA_SIGINFO};
    for (int i = 0; i < 4; i++) sigaction((int[]){SIGSEGV, SIGBUS, SIGILL, SIGFPE}[i], &sa, NULL);
    signal(SIGUSR1, on_usr1);

    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fb = open("/dev/graphics/fb0", O_RDWR);
    ts = open_input("gsl3673");
    if (fb < 0 || ts < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &f)) {
        perror("open");
        return 1;
    }
    // The kernel starts in 16-bit colour, and Android normally changes that. This
    // driver keeps the real format in "nonstd" and ignores the rest until it is zero.
    if (f.line_length != H * 4) {
        printf("switching to 32-bit colour, nonstd was %#x\n", v.nonstd);
        // The power-on picture is still up, in 16-bit colour. Read as 32-bit it shows as two
        // small copies on one side, so stay dark until the first picture of ours is there.
        backlight("0");
        v.nonstd = 0;
        v.bits_per_pixel = 32;
        v.red = (struct fb_bitfield){16, 8, 0}, v.green = (struct fb_bitfield){8, 8, 0};
        v.blue = (struct fb_bitfield){0, 8, 0}, v.transp = (struct fb_bitfield){24, 8, 0};
        v.xres_virtual = H, v.yres_virtual = W * 3, v.xoffset = v.yoffset = 0;
        v.activate = FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE;
        if (ioctl(fb, FBIOPUT_VSCREENINFO, &v)) perror("set 32-bit colour");
        ioctl(fb, FBIOGET_VSCREENINFO, &v);
        ioctl(fb, FBIOGET_FSCREENINFO, &f);
    }
    if (v.xres != H || v.yres != W || v.bits_per_pixel != 32 || f.line_length != H * 4 || f.smem_len < 3 * BYTES) {
        printf("unexpected framebuffer layout: %ux%u, %u bits, line %u, memory %u\n", v.xres, v.yres, v.bits_per_pixel, f.line_length, f.smem_len);
        backlight("255");
        return 1;
    }
    // At power-on the panel still shows the maker's logo from other memory, so
    // ask for our first page until it takes.
    int off = live_page(f.smem_start);
    for (int i = 0; off < 0 && i < 40; i++) {
        v.yoffset = 0;
        v.activate = FB_ACTIVATE_NOW;
        if (ioctl(fb, FBIOPUT_VSCREENINFO, &v)) perror("set screen page");
        usleep(50000);
        off = live_page(f.smem_start);
    }
    printf("screen page at %d, line %u\n", off, f.line_length);
    uint8_t *mem = mmap(NULL, 3 * BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    gfx_px = malloc(BYTES);
    if (mem == MAP_FAILED || !gfx_px) {
        backlight("255");
        return 1;
    }
    ioctl(fb, FBIOBLANK, FB_BLANK_UNBLANK);
    int on = 1;
    ioctl(fb, RK_FBIOSET_VSYNC_ENABLE, &on);
    struct pollfd vs = {open("/sys/class/graphics/fb0/vsync", O_RDONLY), POLLPRI | POLLERR, 0};

    struct input_absinfo a = {0};
    if (!ioctl(ts, EVIOCGABS(ABS_MT_SLOT), &a)) slot = a.value;

    tilt_fd = open_input("gsensor");
    if (tilt_fd < 0) puts("no motion sensor");
    // "inverted" pretends the frame is the other way up, to test without turning it.
    if (argc > 1 && !strcmp(argv[argc - 1], "inverted")) tilt_sign = -1;

    int which = HOME;
    for (int i = 0; i < APPS; i++)
        if (argc > 1 && !strcmp(argv[1], app_names[i])) which = i;
    app_start(which, now_us());
    printf("running, %.1f s after power-on\n", now_us() / 1e6);

    uint64_t stat = now_us(), draw_sum = 0, draw_max = 0, copy_max = 0;
    int drawn = 0, loops = 0, late = 0, lit = 0;
    for (;;) {
        read_touch();
        read_tilt(now_us());
        net_poll();
        keep_time(now_us());
        uint64_t t0 = now_us();
        int drew = app_draw(t0);
        uint64_t t1 = now_us();
        char b[32];
        if (poll(&vs, 1, 100) <= 0) late++;
        lseek(vs.fd, 0, SEEK_SET);
        read(vs.fd, b, sizeof b);
        if (drew) {
            uint64_t c = now_us();
            if (off < 0) off = live_page(f.smem_start);
            if (off >= 0) gfx_copy((uint32_t *)(mem + off), flipped);
            else for (int i = 0; i < 3; i++) gfx_copy((uint32_t *)(mem + i * BYTES), flipped); // cannot tell: fill all three
            // Always, not only after a switch: an earlier run may have stopped while it was dark.
            if (!lit) backlight("255"), lit = 1;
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
            write(s, mem + (off < 0 ? 0 : off), BYTES); // what the panel shows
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
