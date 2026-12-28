# frameo-os

A small, fast OS for a SciShion Frameo P200 photo frame, headed for bare metal.

**Hardware:** Rockchip RK3126 (4x Cortex-A7, about 1 GHz), 1 GB RAM, 800x1280
screen mounted sideways, touch, motion sensor, Mali-400. Stock Android 6.0.1 on
Linux 3.10, with root over adb: `su 0 <command>`.

**Route:** draw on the frame's existing kernel first, build the games there,
then move the same code to bare metal.

- `docs/RECOVERY.md`: how to get back to stock, and what is still untested.
  **Read it before writing to any partition.**
- `first-pixels/`: pauses Android, draws to the screen, reads touch. No flashing.
- `loop/`: the edit-run loop.
- `tools-src/rkread.py`: read-only client for the USB recovery mode.
- `CUSTOM_OS_PLAN.md`: the full plan. Written before testing; the README and docs win where they differ.
- `firmware-backup/`: stock firmware. Not in git.

## Run first pixels

Build:

```powershell
& "$env:LOCALAPPDATA\Android\Sdk\ndk\26.3.11579264\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe" --target=armv7a-linux-androideabi23 -static -O2 -g -Wall -Wextra -funwind-tables -fno-emulated-tls -mfpu=neon-vfpv4 -o build\pixels first-pixels\pixels.c
```

Or build and run in one step with the loop below.

## The edit-run loop

```powershell
.\loop\fr.ps1 run first-pixels\pixels.c 300
```

Builds, swaps the program in and shows its log: about 1.4 s once Android is paused.
Android is paused on the first run and **stays paused**, so Frameo does not boot
between runs. `.\loop\fr.ps1 log` shows the log again.

`.\loop\fr.ps1 stock` should start Android again (**not tested yet**). Unplugging the
frame for ten seconds always does. `first-pixels\run.ps1` is the older one-shot
runner, which restarts Android after every run.

If the frame gets stuck, unplug it for ten seconds and it starts Android again.

## Things we learned the hard way

- `su 0 sh -c '...'` drops the quoted arguments here. Push a script instead.
- `adb shell` turns LF into CRLF, which ruins binary data and checksums. Use `adb exec-out`.
- Two stock programs to distrust: `iotv` (runs as root) and the Adups updater.
- Static programs need `-fno-emulated-tls` and a 64-byte aligned thread-local
  variable, or Android refuses to start them ("TLS segment is underaligned").
- `FBIO_WAITFORVSYNC` succeeds but does not wait. Enable ioctl `0x4629` and poll
  `/sys/class/graphics/fb0/vsync` instead.
- **Page flips are silently ignored** (`FBIOPAN_DISPLAY`, `FBIOPUT_VSCREENINFO`; see
  `first-pixels/flipprobe.c`). Android leaves any of the three pages showing. Read the
  live page from `/sys/class/graphics/fb0/disp_info`, draw off-screen, and copy to
  that page right after vsync.
- A framebuffer screenshot shows memory, not the screen. `run.ps1` only captures page
  0, which may not be the live one. Check `live page` in the log, or ask a human.

## Measured on the frame (2026-12-28)

| What | Result |
|---|---|
| Screen refresh, synced | 34 Hz, no missed refreshes in 5 s |
| Full-screen draw (solid bars, one core) | 3.5 ms of a 29 ms frame |
| Copying a full frame to the screen | 8.2 ms average, 10.8 ms worst |
| adb while Android is paused | stays connected |
| Framebuffer | 800x1280 portrait, 3 pages, red at bit 16, green 8, blue 0 |
| Touch to framebuffer | `fbx = x * 800/1280`, `fby = y * 1280/800`; four real taps within about 25 px |
| Code change to running on the frame | 1.4 s (build 0.3 s), Android already paused |
| Recovery mode back to adb | 14 s |
