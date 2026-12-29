# Our own kernel

**Status: runs on the frame since 28 Dec 2026, from the recovery slot.** Power-on still starts
the Linux version in the main slot. 1.4 MB with every
app, against 6.8 MB for the maker's Linux alone.

```powershell
python -I tools-src\mkkernel.py test    # run it on this PC, with faults too
.\loop\fr.ps1 kernel-check              # build it and check the slot, writing nothing
.\loop\fr.ps1 kernel                    # WRITES it to the recovery slot and starts it once
python -I tools-src\mkkernel.py try     # build it and start it from memory in 2 s, writing nothing
.\loop\fr.ps1 kernel-test 45           # WRITES it, runs it 45 s with a drawing test, comes back, prints its log
.\loop\fr.ps1 kernel-log                # afterwards: what it did
```

The working OS stays in the main slot. The kernel asks for a normal start before it does
anything else, so any restart leads back there: hold the screen for 4 seconds for the
report and 4 more to leave, hold the power button, or pull the plug. A crash shows itself
for 12 seconds and restarts, no touch chip restarts after 30, and a hang is ended by the
watchdog. `kernel` replaces the spare copy of the working OS; `install` puts it back.

## What works

| Part | State |
| --- | --- |
| Screen, touch, opening apps, the report screen | seen working on the frame |
| Turning over | the motion sensor answers on the frame, at 0x27 where Linux finds it at 0x26 (we try both). The picture turns too |
| Power button, watchdog, crash screen | only tested in the emulator, against a model of the chips |
| Storage | saves scores and settings. Saving, and loading after a restart, seen in the frame's log; not yet tried by pulling the plug |
| Clock | the last time saved, or when the image was built if later. Loses the time spent switched off |
| USB | the PC sees an adb device named `picoframe`. Weather and the time through the bridge seen on the frame. Code works too: Claude on the PC can rebuild this system from the frame, see AGENT.md |
| Wi-Fi | none. The chip is a Rockchip RK915: needs the maker's firmware, an SDIO driver, WPA and TCP/IP |
| Processor speed | 1008 MHz as in Linux, up from U-Boot's 600. 889 pictures in 33 s on the frame, all identical |
| Other three cores | not used |

The emulator proves our logic, not the maker's hardware. `os/kernel/model.c` is written from
the same reading of the maker's code as the drivers, so a misreading would pass in both.
Its speeds mean nothing for the frame.

## Wi-Fi: what we know

- The chip is a Rockchip RK915 on SDIO. The backup's `/etc/firmware` has the maker's driver
  (`rk915.ko`, GPL, 108 KB of code, debug info left in) and its firmware (`rk915_fw.bin`, `rk915_patch.bin`).
- The driver's source is public: [stolen/rk915](https://github.com/stolen/rk915), GPL-2.0, with the maker's
  original patch and the chip's datasheet in `docs/`. That port to newer Linux says it
  loses its connection soon after joining, so check it against the maker's original.
- The driver leans on Linux's mac80211. So the chip does the radio work, and scanning, joining, WPA2 and
  everything above are ours to write.
- Code taken from that driver is GPL-2.0, and would make the kernel it is linked into GPL-2.0 too.
- The firmware is the maker's: take it from the frame's backup at build time, keep it out of git.

## USB

`os/kernel/usb.c` runs the controller (Synopsys DWC2 at 0x10180000) and speaks just enough adb for
the PC's own `adb` and `bridge/bridge.py` to work unchanged, with no driver to install.

```powershell
adb shell log              # everything our kernel has noted so far
adb shell touch 1000 350   # press the screen there (1280 x 800)
adb exec-out shot          # the picture as it is drawn: 800 x 1280, 4 bytes a dot, on its side
adb shell linux            # restart into Linux; "again" restarts our kernel
```

- `loop\fr.ps1` does `linux` by itself when a command needs it. Writing a new kernel to the slot still goes through Linux.
- `mkkernel.py try` needs our kernel running. It sends the new one with a checksum; ours saves, turns off
  the caches and jumps to it. After a restart the one in the slot is back.
- adb push takes only the bridge's key. There is no shell and no way to write the chip.
- Our kernel calls the bridge only when asked to. Calling one that is not there freezes adb on
  Windows for 2 seconds each time.

## Storage

`os/kernel/store.c` asks the eMMC chip for single 512-byte blocks and changes none of what U-Boot
set up (8 bits wide). Saves go in the first 1.2 MB of `radical_update` (from sector 2711552), 64 MB that
is blank in our backup. The Linux version keeps its own saves elsewhere; the two do not share.

- It writes only after finding both startup slots in place and its area blank or its own. Any
  doubt, and it saves in memory only and says why in the report.
- A save goes to the next of 64 places with a number and a checksum, and is read back. The one
  before stays, so losing power in the middle loses at most the newest change.
- It saves 0.3 s after the last change and does one block at a time between touches.
- A proper restart leaves the log there too: `loop\fr.ps1 kernel-log`.

## Quick touch

- **The maker's touch code is slow on purpose.** Run by itself in the emulator, it held back
  the first two readings of a movement and then stayed several behind. We read the chip
  directly instead. Its positions are the screen's divided by 1.25, the same way round.
- An answer to a touch is drawn straight into the picture on show, without waiting for the
  next of the panel's 34 frames a second. Animations do wait, so they do not tear.
- **Measured on the frame:** presses are answered in 3 to 6 ms, counted from when the touch chip
  reports. Two answers that redrew the whole screen took 28 ms.
- Only the pressed card or button is redrawn (`gfx_clip`).

## Facts, from the maker's kernel in our backup

- U-Boot loads us at 0x60408000. We move to 0x70000000. RAM is 1 GB from 0x60000000.
- Restart: PMU+0x38 = 0x5242c300 (normal; ...03 recovery, ...01 loader), PMU+0x3c = 0,
  CRU+0x40 = 0x11010000, CRU+0x104 = 0xeca8. PMU 0x100a0000, CRU 0x20000000.
- Screen controller 0x1010e000. 0x00 control, 0x20 picture address, 0x30 line length, 0x34
  and 0x38 sizes, 0x3c position (40, 16), 0x40 and 0x44 scale (0x1000 is 1), 0x90 = 1 applies.
  0x10: bit 1 is set at each frame, bit 9 clears it. Address translation unit at 0x300.
- Touch: GSL3673 at address 0x40 on I2C0 (0x20072000). Reset is GPIO2 C2, ready is GPIO2 C3.
  Its program (20 KB) must be sent at every start; `tools-src/touchfw.py` takes it from the
  backup, and it stays out of git. Fingers are at 0x80; 0xb0 reads 5a5a5a5a when it is well.
- The processor's supply is PWM1 (0x20050010): 1.45 V less 2.8 mV for each percent of pulse. U-Boot
  leaves 1.25 V; the maker's table asks 1.20 V for 1008 MHz. We raise only the clock.
- Motion sensor at 0x26 (0x27 in our kernel) on the same bus: Y is register 4, 1024 counts to 1 g, negative upright.
- GPIO2 B5 must stay high or the frame switches off. The power button is GPIO2 B6, low when pressed.
- The log is at 0x7f100000, where Linux looked for its last log. It picks that place at each
  start, so it may miss ours. The report on the screen does not depend on it.
