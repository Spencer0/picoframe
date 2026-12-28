# Custom OS for the Frameo P200 (RK3126): plan

Planning only. Nothing was run on the frame, installed, downloaded to build with, or built.

Labels used below: **[fact]** read from the device (given to me), **[source]** read in public code or a document, **[unverified]** inferred, with the experiment that settles it. Public vendor source shows how Rockchip's code *can* behave. It does not prove this unit's binaries were built from it.

---

## 0. The decision that is yours

The goal is a blazing-fast OS on the bare metal with no Android in the result. There are two ways to get there, and they are not equal.

| | **Track L: our userland on the vendor kernel** | **Track B: bare metal (our payload, started by the existing U-Boot)** |
|---|---|---|
| What runs | Vendor Linux 3.10 plus one static binary of ours | Only our code, after the Rockchip DDR init, miniloader and U-Boot |
| Android | No framework, apps or Java. The kernel is still the Android vendor kernel | None |
| Keeps | Display, touch, USB/adb, eMMC, audio, Wi-Fi, four cores | What you write |
| Gives up | Full control, shortest boot, the "I wrote the whole thing" result | **Wi-Fi** (realistically), **Mali GPU**, suspend and power management, ext4 access to existing photos at first, adb. Audio is late and hard |
| Difficulty | Easy to medium | Medium to very hard, with a real chance of getting stuck on one driver |
| Feedback | Seconds | Seconds only after a resident loader exists |

**My pick: Track B is the destination, Track L is a short scaffold that comes first.** Use L to build the games, the platform layer and the tools, and to read working register values off the live hardware. Then move to B. All game code is shared, so little of L is thrown away.

Pick L as the destination instead if you want the frame to fetch photos or time over Wi-Fi. I would not plan on porting the RK915 Wi-Fi driver plus WPA and TCP/IP to bare metal.

**Also considered: mainline Linux.** Mainline has RK3128 support, but for RK3126 only the clock driver, and no board ([groundplane summary](https://groundplanestudio.com/silicon/rk3128), third party, checked 2026-10). It is neither bare metal nor quick. Rejected as a target, kept as the best-written driver reference.

**Also not proposed: replacing U-Boot or the miniloader.** That is the one change that can leave you needing to open the case. The plan never writes the loader area or `uboot`.

---

## 1. Gate 0: backup and restore

**State: no backup exists. The backup command was denied at a permission prompt and is still outstanding. Track L stages L1 to L4 may proceed without it because they write only files under `/data/local/tmp`. Every partition write in this plan is blocked until all four checks below pass.**

What to capture (the user runs or approves this; it is not done here):

- Every partition `mmcblk0p1` to `p12`, plus `p13` (userdata, about 28 GB, holds personal photos) if wanted.
- The area **before** partition 1 (about 8 MB: loader, and probably serial/MAC data **[unverified]**), and `mmcblk0boot0` / `boot1` if present.
- SHA-256 computed on the device and on the PC must match. Keep two copies.

The four restore checks:

1. **Loader mode works.** `adb reboot loader`, the PC sees a Rockchip USB device, and a Rockchip tool reads a partition whose hash matches the backup. Exit by resetting from the tool.
2. **Maskrom is reachable.** See section 5. Loader mode depends on a healthy loader on eMMC; maskrom is in the chip and does not.
3. **A write round-trips.** Write a partition's *own* backup back to it (start with `misc`), read it, compare hashes. This is the first write in the plan and needs your explicit go-ahead.
4. **The full restore procedure is written down** with tool versions and sector offsets taken from the device's own partition table.

Standing rules: never "erase flash" or flash a whole generic firmware; never write the loader area, `uboot` or `backup`; write one partition at a time and read it back.

Windows tooling to fetch later, with your approval: Rockchip's RKDevTool and driver installer, or [xrock](https://github.com/xboot/xrock) with a WinUSB driver. `rkdeveloptool` ([usage](https://docs.radxa.com/en/zero/zero3/low-level-dev/rkdeveloptool)) is the usual Linux/WSL route and would need USB passthrough into WSL.

---

## 2. Toolchain and code layout

**Language: C (C11), with a little ARM assembly and NEON intrinsics.** Already on the PC (read-only check):

| Tool | Found | Use |
|---|---|---|
| Android NDK 26.3 and 29.0 | yes | Track L static ARMv7 binary; `llvm-symbolizer` |
| LLVM 19.1 at `S:\LLVM\bin` with `ld.lld`, `llvm-objcopy` | yes | Track B freestanding build |
| VS Build Tools 2022 | yes | PC simulator |
| Python 3.11 | yes | Image packing and host scripts |
| Rust 1.85 | yes, no ARM target installed | not used |
| WSL Ubuntu 22.04, Docker 27 | present, both stopped | only if a Linux-only flashing tool is needed |
| Zig, Go, make on PATH | no | NDK ships `make` and SDK ships `ninja` |

C wins because both ARM builds work with what is installed, and every reference driver you will read is C.

```
core/        games, clock, art, renderer, UI. No libc I/O, no malloc; arena allocator
plat/        plat.h
plat/sim/    Win32 window, mouse as touch
plat/linux/  fbdev + evdev
plat/bare/   startup.S, mmu.c, vop.c, gic.c, i2c.c, touch.c, ...
tools/       fr.ps1, replay, image packer, symbolize
```

```c
typedef struct { uint32_t *px; int w, h, stride; } Surface;   /* physical 800x1280 */
typedef struct { uint32_t t_us; int16_t id, x, y; uint8_t type; } Event; /* logical 1280x800 */

Surface  plat_begin_frame(void);      /* back buffer */
void     plat_present(void);          /* flip at vsync */
int      plat_poll(Event *e);
uint64_t plat_time_us(void);
void     plat_log(const char *s);
int      plat_load(const char *name, void *dst, int max);
void     plat_parallel(void (*fn)(void *, int band, int bands), void *arg);
void     plat_heartbeat(void);
```

Rules that keep it portable: the app exports `init`, `update(event)`, `render(surface)`; the platform owns the loop. Fixed timestep and a seeded RNG, so a recorded touch log replays identically on all three. From day one, also compile `core/` with `--target=armv7a-none-eabi -ffreestanding` so a libc dependency fails the build immediately.

Freestanding builds may need compiler helper routines (64-bit division, `memcpy`). The Windows LLVM may not ship ARM ones **[unverified; first link will tell]**; write the few needed or link the NDK's builtins library.

---

## 3. The stage-one loop (Track L, no flashing)

### What happens to the display, adb and hangs

- **Fighting over fb0:** SurfaceFlinger (and its hwcomposer), `bootanim`, and vendor services such as `iotv`. Stop the framework and check each with `getprop init.svc.<name>`. **[unverified]** that plain `stop` covers SurfaceFlinger on this build, so the commands name it.
- **Blanking:** the screen may already be off, or a suspend may be pending. Unblank with `FBIOBLANK`, set brightness, and take a wake lock.
- **adb:** `adbd` is started by init and should survive `stop` **[unverified on this vendor build; M1 settles it]**. If it does not, power-cycle: nothing here persists.
- **Hangs:** the test program calls `alarm()`, and the same remote shell runs `start` after it exits for any reason. A power cycle always returns to stock.

### First program (`l1.c`)

```c
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/input.h>

int main(int argc, char **argv) {
    alarm(argc > 1 ? atoi(argv[1]) : 30);              /* hard stop, even if we loop */
    setvbuf(stdout, NULL, _IOLBF, 0);
    int fb = open("/dev/graphics/fb0", O_RDWR);
    int ts = open("/dev/input/event0", O_RDONLY);
    struct fb_var_screeninfo v; struct fb_fix_screeninfo f;
    if (fb < 0 || ts < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &f)) {
        perror("open"); return 1;
    }
    printf("%ux%u virt %u bpp %u stride %u R@%u G@%u B@%u\n", v.xres, v.yres, v.yres_virtual,
           v.bits_per_pixel, f.line_length, v.red.offset, v.green.offset, v.blue.offset);
    ioctl(fb, FBIOBLANK, FB_BLANK_UNBLANK);
    uint8_t *m = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
    if (m == MAP_FAILED) { perror("mmap"); return 1; }
    memset(m, 0x20, f.line_length * v.yres);
    for (int y = 0; y < 100; y++)                      /* corner marker: reveals rotation */
        memset(m + y * f.line_length, 0xff, 100 * 4);
    v.yoffset = 0; ioctl(fb, FBIOPAN_DISPLAY, &v);
    int x = 0, y = 0; struct input_event e;
    while (read(ts, &e, sizeof e) == sizeof e) {
        if (e.type == EV_ABS && e.code == ABS_MT_POSITION_X) x = e.value;
        if (e.type == EV_ABS && e.code == ABS_MT_POSITION_Y) y = e.value;
        if (e.type == EV_SYN && e.code == SYN_REPORT && x < (int)v.xres - 8 && y < (int)v.yres - 8) {
            printf("touch %d %d\n", x, y);
            for (int j = 0; j < 8; j++) memset(m + (y + j) * f.line_length + x * 4, 0xff, 32);
            ioctl(fb, FBIOPAN_DISPLAY, &v);
        }
    }
    return 0;
}
```

### Commands (PowerShell)

```powershell
$adb = "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe"
$cc  = "$env:LOCALAPPDATA\Android\Sdk\ndk\26.3.11579264\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe"

# build and push
& $cc --target=armv7a-linux-androideabi23 -static -O2 -g -funwind-tables -mfpu=neon-vfpv4 -o l1 l1.c
& $adb shell "mkdir -p /data/local/tmp/fr"
& $adb push l1 /data/local/tmp/fr/l1
& $adb shell "chmod 755 /data/local/tmp/fr/l1"

# take over the screen for 30 s, then always return to stock
& $adb shell "su 0 sh -c 'trap : HUP; echo fr > /sys/power/wake_lock; stop; stop surfaceflinger; stop run_iotv; cat /sys/class/backlight/rk28_bl/max_brightness; echo 128 > /sys/class/backlight/rk28_bl/brightness; /data/local/tmp/fr/l1 30; start surfaceflinger; start; echo fr > /sys/power/wake_unlock'"

# manual way back
& $adb shell "su 0 start"
```

If PowerShell mangles the nested quotes, push the quoted part as `run.sh` (LF line endings) and call `su 0 sh /data/local/tmp/fr/run.sh`. `run_iotv` is not restarted until reboot. Adjust the brightness value to the printed maximum.

### Then grow the loop

| Piece | How |
|---|---|
| **Supervisor** (`frsup`, on device) | Forks the app, expects a heartbeat on a pipe. On 2 s silence: save `/proc/<pid>/task/*/stack` and registers, kill, restart. After 3 fast crashes, show the crash text and wait. A second touch gesture or `fr stock` runs `start` |
| **Hot reload** | `fr push`: build, push to `app.new`, `mv`, supervisor restarts. App saves its state struct before exit and reloads it. Target: under 5 s end to end **[unverified; time it in M2]**. Restarting is enough; no `dlopen` |
| **Logs** | App writes stdout and a ring file; `adb shell` or `adb logcat` streams. Kernel: `adb shell su 0 cat /proc/kmsg` |
| **Screenshots** | App handles a `shot` command and dumps the visible page. Raw fallback: `cmd /c "adb exec-out su 0 cat /dev/graphics/fb0 > fb.raw"`. **PowerShell 5.1 `>` corrupts binary data, so use `cmd /c`** |
| **Touch replay** | Record logical events inside the platform layer; replay them in the app. Works on PC, Linux and bare metal |
| **Crash backtraces** | Own `SIGSEGV/ABRT/BUS/ILL/FPE` handler on an alternate stack: registers, `_Unwind_Backtrace`, load address. PC side: `llvm-symbolizer --obj=app 0x...` against the unstripped binary |
| **Kernel hang or panic** | Check after a forced test what survives: `/proc/last_kmsg`, `/proc/apanic_console` (the `kpanic` partition suggests it), `/sys/class/rtc`, `/dev/watchdog`. All **[unverified]** |
| **Frame timing** | Timestamp input, render start, render end, flip. On-screen graph plus a CSV. Count missed vsyncs |
| **PC simulator** | Same `core/` in a Win32 window at 1280x800, with the same replay files and an optional 34 Hz cap. It catches logic bugs, not speed or cache bugs |

---

## 4. Rendering and speed targets

**CPU with NEON, for both tracks.** RGA (the 2D blitter) is a later option for rotate and scale. **Skip Mali:** on Linux the blobs are bionic libraries that need dynamic linking and EGL bring-up; on bare metal there is no driver to use.

Numbers to design around:

- One 800x1280x32 page is **4.1 MB**. Panel refresh about 33 to 34 Hz **[unverified; count vsyncs in M2]**, so about **29.4 ms per frame**.
- Scanout alone reads about 140 MB/s. The chip has a **16-bit** DDR3 bus ([datasheet](https://rockchip.fr/RK3126%20datasheet%20V1.0.pdf)), so memory bandwidth is the limit.

| Operation, full screen, one core (**estimates**) | Time |
|---|---|
| Solid fill | 3 to 6 ms |
| Copy from cached buffer to framebuffer | 6 to 12 ms |
| Alpha blend everything | 15 to 30 ms |
| Software rotate 90 degrees (naive / tiled) | 30+ / 10 to 15 ms |

So: draw directly in rotated coordinates (no rotate pass); redraw dirty rectangles in games; render ambient art at 400x640 and scale 2x; split bands across cores; never read back from the uncached framebuffer. RGB565 halves bandwidth if needed.

| "Blazing fast" means | Track L | Track B | Measured by |
|---|---|---|---|
| Power-on to first app frame | at most 6 s | at most 2 s (stretch 1 s) | phone video, 240 fps |
| Touch to photon, median / p95 | 60 / 90 ms | 50 / 75 ms | same video: finger contact to pixel change |
| Frame pacing | no missed vsync in games | same | on-device counter over 10 min |
| Game update + render, p99 | at most 12 ms | at most 12 ms | cycle counter |

All targets are **[unverified]**. The boot floor is set by the Rockchip loader chain, which we keep; measure it first. At 34 Hz the panel itself dominates latency, so sample touch late (just before rendering) and never queue more than one frame.

---

## 5. Rockchip boot facts that shape the plan

| Claim | Status |
|---|---|
| `misc` boot command is read at **16 KiB** into the partition. `boot-recovery` boots recovery; `loader`/`bootloader` are also handled | **[source]** vendor U-Boot [rkloader.c](https://github.com/rockchip-linux/u-boot/blob/rkdevelop/board/rockchip/common/rkloader/rkloader.c) |
| If a partition lacks the `ANDROID!` header, U-Boot takes the kernel from `kernel` and reads that partition as a Rockchip-format (`KRNL`) ramdisk | **[source]** [cmd_bootrk.c](https://github.com/rockchip-linux/u-boot/blob/rkdevelop/common/cmd_bootrk.c) |
| A boot image that fails to load falls back: `boot` to `recovery` to `backup` to USB download mode | **[source]** [fastboot.c](https://github.com/rockchip-linux/u-boot/blob/rkdevelop/board/rockchip/common/rkboot/fastboot.c). This covers a *rejected* image, **not** one that starts and then hangs |
| `fastboot boot` runs an image from RAM, but only when unlocked, and **unlocking erases userdata** | **[source]** [cmd_fastboot.c](https://github.com/rockchip-linux/u-boot/blob/rkdevelop/common/cmd_fastboot.c). Whether this unit offers fastboot is **[unverified]** |
| Vendor U-Boot can show a logo, and checks SD cards for update images at boot | **[source]** [rk_default_config.h](https://github.com/rockchip-linux/u-boot/blob/rkdevelop/include/configs/rk_default_config.h). **An SD card made as a Rockchip "upgrade card" can write eMMC by itself. Never insert one** |
| RK3126 U-Boot builds include OP-TEE, so our payload probably starts in the non-secure world | **[source]** [rk30plat.h](https://github.com/rockchip-linux/u-boot/blob/rkdevelop/include/configs/rk30plat.h); for this unit **[unverified]**: read `CPSR`/SCR behavior in B2 |
| Maskrom accepts a DDR-init blob and then a second program over USB, without eMMC | **[source]** [xrock](https://github.com/xboot/xrock) documents this for RK3128 with `--rc4 on`. RK3126 on this board is **[unverified]** |
| RK3126 DDR, USB-plug and miniloader blobs are published | **[source]** [rkbin RK3126MINIALL.ini](https://github.com/rockchip-linux/rkbin/blob/master/RKBOOT/RK3126MINIALL.ini). RK3126 vs RK3126C matters; the frame's own blob in your backup is the safest |
| Maskrom is entered when no valid loader is found, or by shorting eMMC lines at power-on | **[source, secondhand]** [boot order](https://github.com/sigmaris/u-boot/wiki/RockPro64-boot-sequence), [RK3128 board notes](https://groundplanestudio.com/silicon/rk3128). Where to short on this board is **[unverified]** |
| RK3128-family can boot a specially made SD card without touching eMMC | **[source, secondhand]** [Rockchip SD boot guide](https://doc.9tripod.com/en/docs/rockchip-official-docs/MMC/Rockchip_Developer_Guide_SD_Boot_CN/). Priority on this unit is **[unverified]** |
| **UART2 TX/RX are the SD card's D0/D1 pins** | **[source]** [RK3126 datasheet](https://rockchip.fr/RK3126%20datasheet%20V1.0.pdf), pins 114/113. That this board's slot is wired to them directly is **[unverified]** |

Unknown for this unit: what Reset and the keypad do at power-on. Cheapest test: run `getevent -lt` under stock and press each button. If Reset produces no event it is probably a hardware reset. Then, only after Gate 0 check 1, try holding each key at power-on with and without USB.

### Recovery or boot first?

**Recovery first, always.** Normal boot stays stock. `adb reboot recovery` asks for recovery once through a register, without writing `misc` **[unverified: confirm with stock recovery, and confirm the next power cycle returns to Android]**. A hung test image is then cured by a power cycle. You lose stock recovery (factory reset) until you restore it. `boot` is written only at the very end.

---

## 6. Track B: the bare-metal loop

### How a new build gets into RAM

| Method | eMMC writes | Display already on | Needs | Verdict |
|---|---|---|---|---|
| **Resident loader in `recovery`**: receives builds over USB, jumps to them | one, then none | yes (U-Boot did it) | our USB device driver | **the daily loop** |
| Write each build to `recovery` with `dd` from Android, then `adb reboot recovery` | every build | yes | Gate 0 | **bootstrap only**, about a minute per try |
| Maskrom + xrock | none | **no**: needs full display init | maskrom entry | best for non-display work and as rescue |
| `fastboot boot` | env and **userdata erase** to unlock | yes | fastboot present | use only if you accept the wipe |
| Loader reads the app from SD card | none | yes | SD driver, card swapping | fallback if USB stalls; conflicts with SD-slot UART |
| kexec or a chain-jump kernel module from Linux | none | yes | kexec enabled, or kernel headers we do not have | check `ls /sys/kernel/kexec_loaded`; if present, try it first |

The payload is packed as the "kernel" of an Android boot image. The public U-Boot ignores the header's load address and uses its own, so the startup code must be position-independent until it relocates itself **[source for U-Boot; exact address unverified: print PC on screen in B2]**.

Worth one experiment: load the frame's *own* U-Boot into RAM through maskrom to get its display init without eMMC writes. Its image needs its header handled, and it would then continue into Android unless interrupted. **[unverified, speculative]**

### Logs without known UART pads

1. **On-screen console.** Always present, first thing written.
2. **SD-slot serial.** A microSD (or SD) breakout on D0/D1/GND into a **3.3 V** USB-serial adapter. Confirm the voltage with a meter first. The payload sets the pin mux itself, so card detect does not matter.
3. **USB serial (CDC)** once the USB driver exists. [TinyUSB](https://github.com/hathach/tinyusb) has a driver for this USB core (DWC2); porting it to RK3126 is **[unverified]**.

### Hangs and crashes

- **Watchdog** (`0x2004c000`, DesignWare type per [rk3128.dtsi](https://github.com/torvalds/linux/blob/master/arch/arm/boot/dts/rockchip/rk3128.dtsi)): the loader arms it before jumping; the app pets it once per frame from the main loop only. Before arming, set the boot-mode register so the reset lands back in the loader. That it resets the whole chip, and that the register survives, are **[unverified]**: B3 tests both with a deliberate infinite loop.
- **Exception vectors** for undefined, prefetch abort and data abort: draw registers, `DFAR/DFSR/IFAR/IFSR` and a stack dump on screen, plus a QR code of the same if photographing hex gets old. Send over serial/USB too. Symbolize on the PC.
- **Crash record in RAM** at a reserved address with a magic number and checksum; the loader reports it after the reset. Whether DRAM survives a reset and the DDR re-init is **[unverified]**: write a pattern, reset, read it.
- **Crash-loop escape:** after 3 crashes the loader stays at its own screen. Holding a touch corner at start clears the register and reboots to stock.
- **Power cycle** should always reach stock while `boot` is untouched **[unverified: B3 confirms the boot-mode register clears on power-off]**.

Debugger: `rockchip_jtag` on the command line suggests JTAG on other SD pins (D2 is TCK in the datasheet). Not planned.

### Drivers, references, difficulty

TRM: a partial RK312x TRM is on a community mirror, [rockchip.fr](https://rockchip.fr/) (not official; it has I2S, LVDS, CRU, GRF, GIC and others; I found no display-controller chapter). "Vendor" below means [rockchip-linux/kernel develop-4.4](https://github.com/rockchip-linux/kernel/tree/develop-4.4), the closest public relative of the 3.10 kernel. Addresses are from [mainline rk3128.dtsi](https://github.com/torvalds/linux/blob/master/arch/arm/boot/dts/rockchip/rk3128.dtsi); confirm against the frame's `/proc/device-tree`.

| Piece | Best reference | Difficulty | Notes |
|---|---|---|---|
| Startup, MMU, caches | ARMv7-A manual; U-Boot `arch/arm/cpu/armv7` | medium | Without caches everything is many times slower. Map framebuffer write-combined |
| Serial (`0x20068000`) | 8250-compatible; datasheet pins | easy | |
| **Display: take over from U-Boot** | vendor [rk312x_lcdc.c/.h](https://github.com/rockchip-linux/kernel/tree/develop-4.4/drivers/video/rockchip/lcdc), `0x1010e000` | easy to medium | Point window 0 at our buffer (`WIN0_YRGB_MST` 0x20), wait for frame-start. Depends on U-Boot leaving the panel on **[unverified: is there a logo before the kernel?]** |
| Display: cold init (clocks, DSI or LVDS, panel) | mainline `dw-mipi-dsi-rockchip.c`, `phy-rockchip-inno-dsidphy.c`; vendor `drivers/video/rockchip/transmitter` | **very hard** | Avoid. Needed only for maskrom-only loading. Panel interface type **[unverified]**: read the device tree |
| Timer, interrupts | GICv2 spec; 24 MHz ARM generic timer | easy to medium | The counter may need enabling first **[unverified]** |
| Multicore | mainline `arch/arm/mach-rockchip/platsmp.c` (RK3036 method, SRAM `0x10080000`) | medium, possibly hard | Non-secure state or OP-TEE may change the method |
| Backlight (PWM) | vendor/mainline `pwm-rockchip.c` | easy | |
| Touch: I2C + GSL3673 | vendor [gsl3673.c](https://github.com/rockchip-linux/kernel/blob/develop-4.4/drivers/input/touchscreen/gsl3673.c), `gsl_point_id.c`, mainline `silead.c`, `i2c-rk3x.c` | medium | The chip needs firmware uploaded at every power-on. The public header is for another board: extract this panel's table from your kernel backup **[unverified that this is practical]** |
| SD card | mainline `dw_mmc.c`; U-Boot `dw_mmc`; [FatFs](http://elm-chan.org/fsw/ff/) | medium | Polled I/O is enough. Photos live here |
| eMMC (read, later write) | same | medium to hard | Keep it read-only; a stray write is the worst bug available |
| USB device | TinyUSB DWC2; U-Boot `dwc2` gadget; `0x10180000` | medium with TinyUSB, **hard** from scratch | |
| Clocks and voltage (speed) | vendor `clk` code, mainline `clk-rk3128.c` | medium to hard | Start with loader clocks and read them back. Raising CPU speed needs the right voltage from an unknown power chip |
| Audio | vendor [rk312x_codec.c](https://github.com/rockchip-linux/kernel/blob/develop-4.4/sound/soc/codecs/rk312x_codec.c), TRM I2S chapters, PL330 DMA | **hard** | Plus an amplifier enable pin |
| Accelerometer, IR, keys | vendor `mir3da`, `rockchip_pwm_remotectl` | easy to medium | |
| **Time of day** | unknown | **unknown** | A clock needs a battery-backed clock chip. Check `/sys/class/rtc` and whether time survives unplugging. If not, set time on screen or over USB |
| Wi-Fi, GPU | | not planned | |

**Harvest from live hardware (in Track L):** copy `/proc/device-tree`; dump `/sys/kernel/debug/clk/clk_summary` and `gpio`; save `dmesg`; with a small `/dev/mem` tool, record display, clock, pin-mux and PWM registers while the screen works. Only read blocks that are clocked and in use; touching a gated block can freeze the chip. Whether `/dev/mem` and debugfs exist here is **[unverified]**.

---

## 7. Milestones

"Writes" means persistent changes to the frame. Order: G0 can run in parallel with L1 to L4.

| # | Visible result | Pass check | Writes | Undo |
|---|---|---|---|---|
| **L1** (one evening, no flashing) | Grey screen, white corner, dots follow your finger | Marker and dots appear; touch lines print; after exit the stock slideshow returns; adb stayed up | files in `/data/local/tmp/fr`, runtime backlight | `su 0 start` or power cycle; delete folder |
| L2 | Moving test pattern with frame graph | Edit to screen under 5 s; forced hang and forced segfault both recover and symbolize; measured refresh and copy speed recorded | same | same |
| L3 | First game, on PC and frame | A recorded touch log gives the same final screen on both | same | same |
| L4 | Clock, ambient art, 2048, Snake, Breakout, slideshow; register harvest saved on PC | 30 min run, no missed vsync in games | same | same |
| **G0** | Loader-mode read of a partition matches | All four checks in section 1 | one identical rewrite of `misc` | restore `misc` from backup |
| B1 (recon) | Notes: logo yes/no, keys, device tree, maskrom | Maskrom seen on the PC and a DDR blob accepted | none | power cycle |
| B2 | **Our first bare pixels**: colored bars and text with registers | Appears via `adb reboot recovery`; power cycle returns to Android | `recovery` (gated on G0) | write stock `recovery` back |
| B3 | On-screen and serial log, frame counter at vsync | Caches and timer interrupt on; deliberate hang resets by watchdog; fault screen symbolizes | `recovery` | same |
| B4 | Loader screen "waiting"; new build appears seconds after `fr push --bare` | 20 loads in a row with no eMMC write | `recovery`, then none | same |
| B5 | Finger dots, bare metal | Replay and live touch both work after cold power-on | none | power cycle |
| B6 | **All L3/L4 games and art, unchanged source** | Targets in section 4 met; four cores if achievable | none | power cycle |
| B7 | Photos from SD card | FAT32 card slideshow | none | remove card |
| B8 | **Power on straight into our OS, no Android** | Under the boot target, 20 cold boots; loader still reachable; restore to stock rehearsed once | `boot` (gated on G0 and tested maskrom) | write stock `boot` back through loader mode or maskrom |
| B9 (optional) | Sound in games | Clean tone, no glitches | `boot` | same |

At B8 there is no adb. Recovery from a bad image is USB download mode or maskrom, which is why both are proven first. Leaving `kernel`, `system` and `userdata` in place costs nothing and keeps the return to stock to a single partition. Wiping them is unnecessary.

### Optional side step: own init on the vendor kernel (Track L as final)

If you choose L as the destination: build a `recovery` ramdisk that **keeps the stock `init`** but whose `init.rc` starts only `ueventd`, `adbd` and `frsup`. That is less risky than replacing `init`. It must configure USB as stock does (VID 2207, functionfs at `/dev/usb-ffs/adb`), run adbd as root, mount `/system` read-only, load needed modules, and leave a way back (`adb reboot`). Package it in whatever format the stock `recovery` uses (check its header in the backup). Iterate by pushing to the running system; rewrite the ramdisk only when startup changes. Move it to `boot` only after it has proven adb over many cold boots. Writes: `recovery`, later `boot`, both gated on G0.

---

## 8. Biggest risks

1. **No backup, and maskrom entry unknown.** A bad write could need the case opened, or be unrecoverable without the backup.
2. **This unit's U-Boot may differ from the public source** (image format, fallback, boot register, fastboot, signature checks).
3. **Display handoff.** If U-Boot does not leave the panel running, B2 turns into the hardest job in the table.
4. **Touch firmware** extraction and point processing.
5. **USB device driver**: without it the bare-metal loop stays at about a minute, or needs card swapping.
6. **No Wi-Fi and possibly no real-time clock** on bare metal, which matters for a clock and photo frame.
7. **Non-secure/OP-TEE restrictions** on multicore and clock control.
8. **The test frame is the only frame.** A spare unit would reduce the cost of every risk above.

## 9. Cheapest experiments, in order

1. Watch a cold boot on video: logo before Android? Time to each stage.
2. `getevent -lt`, press every button.
3. L1: does adb survive `stop`; rotation direction; pixel order.
4. `cat /proc/device-tree/...`, `dmesg`: panel type, touch address, RTC, SoC variant.
5. `ls /sys/kernel/kexec_loaded /dev/mem /dev/watchdog /sys/class/rtc /proc/last_kmsg`.
6. Unplug for a day: does the time survive?
7. `adb reboot loader` (no writes): does the PC see a Rockchip device?
8. SD breakout with serial adapter, card slot only: any boot text?
9. After backup: check headers of `boot` and `recovery` (`ANDROID!` or `KRNL`).

## Source notes

Vendor U-Boot (`rkdevelop`) and kernel (`develop-4.4`) lines were read from the public repositories; there was no `develop-3.10` copy of the codec file at the URL tried. The RK3126 pin and display facts come from text extracted from the mirrored datasheet. Items marked secondhand come from third-party summaries. The Rockchip wiki and the Firefly RK3128 pages could not be fetched.
