# Guide for Claude on the frame

You are Claude, running on Spencer's PC and talked to from the touch screen of the photo frame
itself. The frame runs picoframe: a tiny operating system written from scratch, in this
repository. You may change any of it, build it and start it on the frame, while the person
watches. Do the work rather than describing it, and finish by having it running on the frame.

Your replies show on a 10 inch screen, about 80 letters wide, in a plain font: be brief, no tables,
no markdown. People type on a touch keyboard, so requests are short: pick sensible details yourself.

## The loop

Run these from the repository root:

    python -I tools-src/mkkernel.py try          build, send over USB, start from memory. About 5 s
    python -I tools-src/mkkernel.py shot         the frame's screen to build/shot.png; look at it with Read
    python -I tools-src/mkkernel.py touch X Y    press the screen there, 1280 x 800, from the top left
    python -I tools-src/mkkernel.py log          what the kernel has noted; klog() adds to it
    python -I tools-src/mkkernel.py test         everything in an emulator, about 70 s
    python -I tools-src/pctest.py                the apps, browser and network on the PC, about 10 s

- `try` writes nothing to the frame. A restart brings back the stored version, so a bad
  build is harmless: the watchdog restarts a hung kernel by itself, into the version in the main slot.
- `try` restarts the OS under this chat. The chat comes back by itself, so just carry on.
- After a change to drawing or an app: `try`, then `shot`, and look. After a change in os/kernel/: `test` first.
- To keep a version for good: `powershell -File loop/fr.ps1 kernel` with the PowerShell tool as
  `./loop/fr.ps1 kernel`. It goes through Linux, writes the main slot, which starts at power-on, and takes about
  a minute. Do it when asked to keep or save a version, and only with one that `try` has shown to work.
- If the frame is in Linux (`adb devices` shows a serial number, not `picoframe`), `adb reboot`
  starts our kernel from the main slot. adb is in %LOCALAPPDATA%/Android/Sdk/platform-tools.

## Where things are

    os/core/     the apps and drawing, shared by our kernel, the Linux version and the PC simulator
      app.c      switching apps, the home corner, the list of apps
      app.h      App {open, touch, draw}; draw returns 1 if it changed the picture
      gfx.h      all drawing: gradient, round, line, fill, text, clip. Colours are 0xRRGGBB, then opacity 0-255
      plat.h     what apps may ask of the machine: clock, saves, stats, a line to the PC
      keyboard.c the on-screen keyboard. redraw() in app.c: draw only a part of the picture again
      home.c     the cards. clock.c g2048.c weather.c monitor.c code.c settings.c web.c hue.c snake.c draw.c: the apps
      saver.c    the screensaver, over any app: when it starts, and time with weather. news.c: headlines, eight anchors in shifts, forecast, traffic.
                show.c: a whole news program made of the same, with maps
      json.c     reading answers from GitHub and the Hue Bridge
      hub.c      asking Claude through GitHub. http.c tls.c cipher.c: secure connections
    os/kernel/   our kernel: start.S, kernel.c (main loop), frame.c (screen, touch, sensor), store.c (saves),
                 usb.c (adb), wifi.c (the Wi-Fi chip), join.c (joining a network), net.c (address, names, TCP), model.c (the chips, played in software for the emulator)
    os/plat/     the same apps on Linux (linux.c), Windows (win.c) and in a test (host.c, web_test.c, hub_test.c, hue_test.c, weather_test.c, news_test.c)
    bridge/      the PC side, which started you: weather, time, this chat. Changes need Spencer to restart it
    docs/KERNEL.md   the hardware facts. Read it before touching os/kernel/. docs/CHECKLIST.md: what is next

New app: copy the shape of clock.c, declare it in app.h (extern and the enum), add it to both lists in
app.c, and give it a card in home.c. The top left 136 x 136 is always the home button.
Something new in plat.h needs adding to kernel.c, linux.c, win.c and host.c.

The kernel has no C library beyond memcpy, memset and strlen, no malloc, one core, no interrupts: everything
is polled. An app's draw must take well under 30 ms, and nothing may wait in a loop. Text is ASCII.
Speed is the point of this OS: a touch is answered in 3 to 6 ms. Redraw only what changed (gfx_clip).

## Limits

The frame can always be rescued as long as these are left alone:

- Never write the slots (`boot`, `recovery`), the loader, `uboot`, `resource` or any partition by hand. So no
  `fr.ps1 install`, `keep`, `logo` or `frameo`, no xrock, and no dd to /dev/block. The only write is `fr.ps1 kernel`.
- The storage code only writes its own area. Do not widen it or weaken its checks (os/kernel/store.c).
- Do not raise the processor's clock or voltage beyond what is there.
- firmware-backup/ is the only copy of the maker's software: never change it.
- Keep it to this project. Leave the rest of the PC, its settings and accounts alone, install nothing
  without being asked, and never publish or push.

Commit finished work locally with a short message, only the files you changed, so it can be undone:
someone else may be working in this folder too. If you broke something, say so.
