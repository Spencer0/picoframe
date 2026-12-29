# picoframe

A small, fast OS for a SciShion Frameo P200 photo frame, headed for bare metal.

**Hardware:** Rockchip RK3126 (4x Cortex-A7, about 1 GHz), 1 GB RAM, 800x1280
screen mounted sideways, touch, motion sensor, Mali-400. Stock Android 6.0.1 on
Linux 3.10, with root over adb: `su 0 <command>`.

**Route:** draw on the frame's existing kernel first, build the games there,
then move the same code to bare metal.

- `docs/CHECKLIST.md`: the roadmap: what we have, what is missing, in which order.
- `docs/RECOVERY.md`: how to get back to stock, and what is still untested.
  **Read it before writing to any partition.**
- `first-pixels/`: pauses Android, draws to the screen, reads touch. No flashing.
- `docs/CLAUDE_ON_GITHUB.md`: changing the frame from the frame, without a PC.
- `bridge/`: the PC side: weather, the time and the coding agent.
- `os/`: the home screen and its apps. `core/` is portable, `plat/` is per machine.
- `os/boot/`: startup without Android. See [docs/BOOT.md](docs/BOOT.md).
- `os/kernel/`: our own kernel, without Linux. See [docs/KERNEL.md](docs/KERNEL.md).
- `loop/`: the edit-run loop.
- `tools-src/rkread.py`: read-only client for the USB recovery mode.
- `CUSTOM_OS_PLAN.md`: the full plan. Written before testing; the README and docs win where they differ.
- `firmware-backup/`: stock firmware. Not in git.

**The frame now starts straight into our OS, not Frameo.** `run os` swaps in a new build
until the next restart; [docs/BOOT.md](docs/BOOT.md) covers making it permanent and going
back. Notes below about pausing Android apply only if Frameo is put back.

## The home screen

```powershell
.\loop\fr.ps1 run os
```

Add `clock`, `2048`, `weather`, `monitor` or `code` to open that app directly. Saves live on the frame in
`/data/local/tmp/fr/*.sav`, so swapping in a new build keeps the game.

- **Every app:** the top left corner always goes home.
- **Clock:** tap the time for 12 or 24 hour. The home button fades after 4 seconds.
- **2048:** swipe to play. "New game" asks for a second tap mid-game.

- **Weather:** tap the temperature for Celsius. Needs the bridge for updates and keeps the last forecast.
- **System:** CPU, memory and storage, twice a second.
- **Web:** a text browser. Tap the address to type one, or words to look up on Wikipedia.
- **Code:** type a request, and Claude Code does it: [through GitHub](docs/CLAUDE_ON_GITHUB.md), or on the PC with the bridge.

**Turn the frame upside down** and the picture and touch follow after half a second.
Add `inverted` at the end of the run command to test that without turning it.

## The simulator

```powershell
.\loop\fr.ps1 sim
```

The same apps in a window on this PC, with the mouse as the finger. Press F to turn the
frame over. It has its own saves in `build/sim`. For weather and Code, also run
`python bridge\bridge.py sim`; it runs beside the frame's bridge. Close the window
before building again. Speed, touch feel and startup still need the real frame, and the
bare metal kernel has its own emulator: [docs/KERNEL.md](docs/KERNEL.md).

## The PC bridge

```powershell
python bridge\bridge.py
```

Leave it running. It reaches the frame through the USB cable and reconnects by itself.
Sign Claude Code in once, in your browser, before using the Code screen:

```powershell
python bridge\bridge.py login
```

- **Place:** put `{"place": "Your City"}` in `bridge/config.json` (not in git). The
  default, Los Angeles, is a guess from the time zone. Forecasts come from Open-Meteo,
  which gets the place and nothing else about you.
- **What the agent can do:** change anything in this project, run commands on this PC, use
  the web, and build and start new versions on the frame. So whoever can touch the frame while the
  bridge runs can have commands run on this PC. `docs/AGENT.md` is what it is told.
- **What holds it back:** your own Claude Code rules, and a list in `bridge/bridge.py` that refuses
  writing the loader, and the slots except through `fr.ps1 kernel`. That stops mistakes; it is not a wall.
- **Who can talk to it:** only programs on this PC or the frame that hold a random key,
  made fresh each time the bridge starts.
- **Tests:** `python bridge\test_bridge.py` uses a stand-in agent.

To add an app: write `os/core/name.c` with an `App` (open, touch, draw), then add it
to the list in `app.c` and the cards in `home.c`.

Test on the PC (2048 rules, touch paths, pictures of each screen in `build/shots`):

```powershell
& S:\LLVM\bin\clang.exe -O1 -Wall -Wextra -D_CRT_SECURE_NO_WARNINGS -Ios/core (Get-ChildItem os\core\*.c).FullName os\core\font.S os\plat\host.c -o build\host.exe
```

```powershell
.\build\host.exe build\shots
```

`tools-src/bakefont.py` (needs Pillow) turns the fonts in `os/assets` into
`font.bin`. They are Roboto, copied from the frame, Apache License 2.0.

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
- The static libc's `rename()` fails here, silently if unchecked: it uses a system
  call newer than this 3.10 kernel. Use `syscall(SYS_renameat, ...)`, and check
  the result of any other modern call too.
- No clock chip shows up in Linux (`/sys/class/rtc` is missing). The time comes from
  Android over Wi-Fi at power-on, so an OS without Android needs its own answer.
- The bridge sends the time too, so our program can set the clock without Android.
- The motion sensor is the input device named `gsensor`; its Y axis reads negative when
  upright. It was already on after Android started. Starting it without Android is untested.
- Touch positions arrive per finger slot, and the first finger may not be slot 0.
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
| Home screen program, full redraw (2048) | 15 ms draw + 8 to 10 ms copy |
| adb while Android is paused | stays connected |
| Framebuffer | 800x1280 portrait, 3 pages, red at bit 16, green 8, blue 0 |
| Touch to framebuffer | `fbx = x * 800/1280`, `fby = y * 1280/800`; four real taps within about 25 px |
| Code change to running on the frame | 1.4 s (build 0.3 s), Android already paused |
| Recovery mode back to adb | 14 s |
