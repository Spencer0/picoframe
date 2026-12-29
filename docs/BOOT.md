# The Linux version, and the startup slots

**Status: this is the spare.** Since 29 Dec 2026 the main slot (`boot`) holds our own kernel,
[KERNEL.md](KERNEL.md), and the spare (`recovery`) this Linux version. The home screen is up about 5.5 s after Linux starts.
Frameo's files are still in `system` and `userdata`; its startup is only in our backup.

```powershell
.\loop\fr.ps1 run os       # build and swap in a program, until the next restart
.\loop\fr.ps1 install      # WRITES that build to the recovery slot and starts it once
.\loop\fr.ps1 keep         # WRITES the same image to the main slot, instead of our kernel
.\loop\fr.ps1 frameo       # WRITES Frameo's startup back to both slots and starts it
```

`check` and `keep-check` do everything except the write. The main slot is only written while Linux
runs from the spare, or with the image the spare holds. `install` replaces the way back, so it is rarely needed.

## If it does not start

1. `adb reboot recovery` starts Linux from the spare. Our kernel does that by itself when it fails.
2. Or `adb reboot loader`, then use the tools in [RECOVERY.md](RECOVERY.md). Tested from our OS.
3. **Not tested:** reaching the loader when neither slot starts.

`loop/slot.sh` finds slots by name, then checks place, size and checksum, and reads back.
**Never use partition numbers.** Recovery is `mmcblk0p6` when the main slot started and
`mmcblk0p7` when recovery did, where `p6` is the main slot.

## What is in the image

`tools-src/mkboot.py` takes the kernel, hardware description, `init` and `adbd` unchanged
from the recovery backup. `os/boot/init.rc` replaces Android's startup: mount storage, start
USB, start our program. Images are not signed; U-Boot checks a SHA-1 that covers the
three parts and the header fields from byte 32 to 576. `mkboot.py test` rebuilds the
original image exactly.

What Android did for us and our program now does: switch to 32-bit colour, start the
motion sensor (ioctl `'a', 3` on `/dev/mma8452_daemon`, tested by switching it off and on)
and keep the time (last known time until the PC bridge connects, which also sends the
time zone).

## The power-on picture

```powershell
.\loop\fr.ps1 logo-check   # draws ours (build/logo.png) and checks the frame, writing nothing
.\loop\fr.ps1 logo         # WRITES it; add 'turned' to both for a frame that stands the other way up
.\loop\fr.ps1 logo-stock   # WRITES the maker's picture back
```

**On the frame since 28 Dec 2026.** U-Boot does not use the copy in our images. Its code looks for
a `logo` partition, which this frame does not have, then takes `logo.bmp` from `resource`.
That partition also holds the hardware description U-Boot needs, so `loop/logo.sh` writes
only the sectors of the two pictures and checks the rest against the backup.

Partitions start 8192 sectors later than the loader's `mtdparts` list says. The frame's `dd` has no `conv`.

## Lessons

- The screen driver keeps its real colour format in the `nonstd` field and accepts, then
  ignores, any other request until that is zero. It reads 4 (16-bit) at power-on. A
  screen that was already switched hides the bug, so test this from a cold start.
- The power-on picture is 16-bit. Switching to 32-bit while it is up shows it twice, squashed, on
  one side. The backlight now stays off from the switch to our first picture. Seen fixed
  on the frame. Our own kernel changes format and picture in the same frame.
- Page flips work here. They never did while Android had set up the screen.
- The maker's `adbd` always gives up root, and the system's `su` needs an Android
  service. `os/boot/su.c` is our own, open to the USB shell only, as Frameo's was.
- This `init` has no `setcon` or `load_all_props`, and the shell has no `sed`.
- USB only connects about 15 s after power-on, long after the home screen is up.

## Next

Our own kernel, without Linux, has taken over: [KERNEL.md](KERNEL.md).
