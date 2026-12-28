# Starting straight into our OS

**Status: built and dry-run on the frame, never written or started yet.**

The frame has two startup slots with the same kernel: `boot` (Frameo) and `recovery`.
We put our image in `recovery` and leave `boot` alone.

- `adb reboot recovery` starts our OS. That request lasts for one start, so a power
  cycle should go back to Frameo. If our OS hangs, unplug the frame.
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

`loop/slot.sh` writes only `mmcblk0p6`, after checking its name, place and size and the
image's checksum. It reads the slot back afterwards.

## What is in the image

`tools-src/mkboot.py` takes the kernel, hardware description, `init` and `adbd` unchanged
from the recovery backup. `boot/init.rc` replaces Android's startup: mount storage, start
USB, start our program. Images are not signed; U-Boot checks a SHA-1 that covers the
three parts and the header fields from byte 32 to 576. `mkboot.py test` rebuilds the
original image exactly.

What Android did for us and our program now does: choose the screen page, start the
motion sensor (ioctl `'a', 3` on `/dev/mma8452_daemon`, tested by switching it off and on)
and keep the time (last known time until the PC bridge connects).

## Next

1. Install and start it. Measure power-on to home screen.
2. Start it at every power-on. U-Boot looks for a recovery command in `misc`, which may
   do this without touching Frameo's slot.
3. Replace the kernel with our own code, the real bare metal.
