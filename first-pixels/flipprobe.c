// Tries several ways to change the visible framebuffer page and reads back from
// the display controller which page is really being scanned out.
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/fb.h>

__attribute__((used)) static _Thread_local _Alignas(64) char tls_align = 1;

static unsigned scanout(void) {
    char b[2048];
    int fd = open("/sys/class/graphics/fb0/disp_info", O_RDONLY);
    int n = read(fd, b, sizeof b - 1);
    close(fd);
    b[n > 0 ? n : 0] = 0;
    char *p = strstr(b, "YRGB buffer addr:");
    return p ? strtoul(p + 17, NULL, 16) : 0;
}

int main(void) {
    alarm(20);
    setvbuf(stdout, NULL, _IOLBF, 0);
    int fb = open("/dev/graphics/fb0", O_RDWR);
    struct fb_var_screeninfo v0, v;
    struct fb_fix_screeninfo f;
    if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v0) || ioctl(fb, FBIOGET_FSCREENINFO, &f)) {
        perror("open");
        return 1;
    }
    printf("smem_start %#lx, page %u bytes, yoffset %u, activate %#x, nonstd %#x, grayscale %#x\n",
           f.smem_start, f.line_length * v0.yres, v0.yoffset, v0.activate, v0.nonstd, v0.grayscale);
    printf("at start: scanout %#x\n", scanout());
    static const char *names[] = {"pan, activate VBL", "pan, activate NOW", "pan, then unblank",
                                  "put var NOW", "put var NOW|FORCE", "put var, then pan"};
    for (int m = 0; m < 6; m++) {
        printf("%-24s", names[m]);
        for (int page = 0; page < 3; page++) {
            int r = 0;
            v = v0;
            v.yoffset = page * v.yres;
            v.activate = m == 0 ? FB_ACTIVATE_VBL : m == 4 ? FB_ACTIVATE_NOW | FB_ACTIVATE_FORCE : FB_ACTIVATE_NOW;
            if (m <= 2) r = ioctl(fb, FBIOPAN_DISPLAY, &v);
            if (m == 2) r |= ioctl(fb, FBIOBLANK, FB_BLANK_UNBLANK);
            if (m >= 3) r = ioctl(fb, FBIOPUT_VSCREENINFO, &v);
            if (m == 5) r |= ioctl(fb, FBIOPAN_DISPLAY, &v);
            int e = r ? errno : 0;
            usleep(100000);
            unsigned a = scanout();
            printf(" | want %d got %#x (page %.1f)%s%s", page, a, (a - (double)f.smem_start) / (f.line_length * v.yres),
                   e ? " " : "", e ? strerror(e) : "");
        }
        printf("\n");
    }
    ioctl(fb, FBIOPUT_VSCREENINFO, &v0);
    return 0;
}
