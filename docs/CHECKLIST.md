# picoframe roadmap

**Goal:** a frame that needs no PC. You ask it for an app, and a few minutes later it runs it.
Claude works on GitHub, with your own subscription; the frame asks, fetches and starts.

Each step is tried from the spare slot before it counts as done.

## What we have

- [x] Our own kernel, without Linux: screen, touch in 3 to 6 ms, motion sensor, 1008 MHz
- [x] Home screen, Clock, 2048, Weather, Monitor, Code, and an on-screen keyboard
- [x] USB link to the PC: weather, time, Code, screenshots, log
- [x] New kernels started over USB in 2 seconds, without writing to the chip
- [x] Claude on the PC can change picoframe itself, asked from the frame
- [x] Scores and settings saved *(works across restarts; pulling the plug not tried yet)*
- [x] Our own power-on picture, test runs on the PC

## What is missing, in order

### 1. Internet

The largest gap. The compiler does not need it, but everything that drops the PC does.

- [x] **Wake the Wi-Fi chip**: power it, talk to it (SDIO), load its firmware
- [x] **List the networks nearby**: 0.6 s to start, 1.4 s to look
- [x] **Pick one** in Settings, from a list
- [x] **Join it**: type the password on the frame, WPA2, stay connected, come back after a restart
- [x] **Network basics**: get an address, look up names, TCP
- [x] **Secure connections** (HTTPS): TLS 1.3, the time from the internet
- [x] **A browser**: text and links, made for Hacker News
- [ ] **Time and weather with the cable to the PC out.** The time does; the weather still comes over the cable

### 2. Claude, asked from the frame, without a PC

[How it works, and the three things to set up](CLAUDE_ON_GITHUB.md). No API key: Claude Code runs in your GitHub repository.

- [x] **Ask** in the Code app, and follow the answer
- [x] **Build on GitHub**: the kernel needs only clang and lld now, and none of the makers' files
- [x] **Fetch a new system and start it**, without a cable
- [x] **Connect it**: push, the Claude token in the repository, a GitHub token on the frame
- [x] "Add a snake game to the home screen", start to finish: 3.5 minutes
- [ ] The same with the cable to the PC out

### 3. Nicer

- [x] **Keep a fetched system** through a restart, going back by itself if it does not start well
- [x] **Choose the apps** on the home screen, in Settings
- [ ] **Apps apart from the system**, so that a broken one closes and the frame goes on. Then a restart is not needed either

### 4. Ours starts first

Done on 29 Dec 2026. What is left needs hands on the frame.

- [ ] Pull the plug during use: scores still there
- [ ] Power button works
- [x] Our kernel in the main slot, Linux in the spare. Pulling the plug is the way back from Linux

## Whenever we feel like it

- [x] Lights on a Hue Bridge: rooms and lights on and off
- [x] Lights: brightness, eight colors, and the scenes Read, Relax and Rest. No other whites, on request
- [x] Draw: eight colors, three widths and an eraser. The drawing lasts until a restart
- [x] Weather and summer time without the PC, straight from Open-Meteo
- [x] Screensavers: time and weather, headlines read by a news anchor, or a whole news program. Picked in Settings
- [x] News: eight anchors in shifts of three hours, an empty chair at night, the forecast, and traffic (Washington State only)
- [x] Lights: zones, and sliding on a tile to dim it. Tap: on or off, hold: color
- [ ] Pick the place for the weather on the frame itself
- [ ] More games, photo slideshow, night mode
- [x] Settings: a smooth picture without tearing, or the quickest answer to a touch
- [ ] More settings: brightness, 12/24 hour
- [ ] Faster 2048 (28 ms a full redraw), drawing on all four cores
- [x] Start the right way up at once, not turned a second later
- [ ] Clear out Frameo's leftover files
