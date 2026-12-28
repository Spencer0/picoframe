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
- `tools-src/rkread.py`: read-only client for the USB recovery mode.
- `CUSTOM_OS_PLAN.md`: the full plan. Written before testing; the README and docs win where they differ.
- `firmware-backup/`: stock firmware. Not in git.

## Run first pixels

Build:

```powershell
& "$env:LOCALAPPDATA\Android\Sdk\ndk\26.3.11579264\toolchains\llvm\prebuilt\windows-x86_64\bin\clang.exe" --target=armv7a-linux-androideabi23 -static -O2 -g -Wall -Wextra -funwind-tables -mfpu=neon-vfpv4 -o build\pixels first-pixels\pixels.c
```

Run:

```powershell
powershell -ExecutionPolicy Bypass -File first-pixels\run.ps1
```

If the frame gets stuck, unplug it for ten seconds and it starts Android again.

## Things we learned the hard way

- `su 0 sh -c '...'` drops the quoted arguments here. Push a script instead.
- `adb shell` turns LF into CRLF, which ruins binary data and checksums. Use `adb exec-out`.
- Two stock programs to distrust: `iotv` (runs as root) and the Adups updater.
