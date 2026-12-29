# Starting straight into our OS

**Status: works from the recovery slot.** Cold start proven on 28 Dec 2026: home screen
4.9 s after Linux starts, USB back 18 s after the restart command.

The frame has two startup slots with the same kernel: `boot` (Frameo) and `recovery`.
We put our image in `recovery` and leave `boot` alone.

- `adb reboot recovery` starts our OS. That request lasts for one start, so a power
  cycle should go back to Frameo (not tried yet). If our OS hangs, unplug the frame.
- **Frameo restores the original recovery each time it starts**
  (`/system/bin/install-recovery.sh`), so after Frameo has run, install again.
- While our image is in the slot, Frameo's factory reset and system updates will not work.

```powershell
.\loop\fr.ps1 run os      # build the program
.\loop\fr.ps1 check       # build the image and test everything except the write
.\loop\fr.ps1 install     # WRITES the recovery slot, then starts it
.\loop\fr.ps1 uninstall   # WRITES the original recovery back
.\loop\fr.ps1 stock       # back to Frameo
```

`loop/slot.sh` finds the slot by name, then checks its place and size and the image's
checksum. **Never use partition numbers:** recovery is `mmcblk0p6` under Frameo but
`mmcblk0p7` in our OS, where `p6` is Frameo's own slot. It reads the slot back afterwards.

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

## Lessons

- The screen driver keeps its real colour format in the `nonstd` field and accepts, then
  ignores, any other request until that is zero. It reads 4 (16-bit) at power-on. A
  screen that was already switched hides the bug, so test this from a cold start.
- Page flips work here. They never did while Android had set up the screen.
- The maker's `adbd` always gives up root, and the system's `su` needs an Android
  service. `os/boot/su.c` is our own, open to the USB shell only, as Frameo's was.
- This `init` has no `setcon` or `load_all_props`, and the shell has no `sed`.
- USB only connects about 15 s after power-on, long after the home screen is up.

## Next

1. Take over Frameo's `boot` slot (12 MB; the image is 10.0 MB), so it starts at every
   power-on. Keep a copy in `recovery` as the spare.
2. Replace the kernel with our own code, the real bare metal.
