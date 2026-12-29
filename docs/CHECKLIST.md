# picoframe roadmap

**Goal:** a frame that needs no PC. You ask it for an app, and it writes, compiles and runs it.
Claude itself stays online; everything else happens on the frame.

Each step is tried from the spare slot before it counts as done.

## What we have

- [x] Our own kernel, without Linux: screen, touch in 3 to 6 ms, motion sensor, 1008 MHz
- [x] Home screen, Clock, 2048, Weather, Monitor, Code, and an on-screen keyboard
- [x] USB link to the PC: weather, time, Code, screenshots, log
- [x] New kernels started over USB in 2 seconds, without writing to the chip
- [x] Claude on the PC can change picoframe itself, asked from the frame
- [x] Scores and settings saved *(works across restarts; pulling the plug not tried yet)*
- [x] A Linux card on the home screen, our own power-on picture, test runs on the PC

## What is missing, in order

### 1. Internet

The largest gap. The compiler does not need it, but everything that drops the PC does.

- [x] **Wake the Wi-Fi chip**: power it, talk to it (SDIO), load its firmware
- [x] **List the networks nearby**: 0.6 s to start, 1.4 s to look
- [x] **Pick one** in Settings, from a list
- [x] **Join it**: type the password on the frame, WPA2, stay connected, come back after a restart
- [ ] **Network basics**: get an address, look up names, TCP (lwIP is a candidate)
- [ ] **Secure connections** (HTTPS): a small TLS library, good random numbers, the right time
- [ ] **Time and weather with the cable to the PC out.** Internet counts as done here

### 2. Apps added while it runs

- [ ] **Load an app without restarting**, first one compiled on the PC and sent over USB
- [ ] **Survive a broken app**: a crash or endless loop closes the app, not the frame
- [ ] **Files**: somewhere to keep apps and their source. Today there is only room for scores and settings

### 3. A compiler on the frame

- [ ] **TinyCC on our kernel**: compile a small app from memory and run it
- [ ] Errors good enough for Claude to fix its own mistakes

### 4. Claude on the frame, without a PC

Needs 1, 2 and 3.

- [ ] **Our own small agent**: talk to the Claude API, edit files, compile, run, look at the screen
- [ ] An API key kept on the frame. It is billed by use, apart from a Claude subscription, so set a spending limit
- [ ] "Make me a snake game", start to finish, with the cable to the PC out

### 5. Ours starts first

Can happen any time after a few days of normal use; nothing above waits for it.

- [ ] Pull the plug during use: scores still there
- [ ] Power button works
- [ ] The Linux card can start Linux from the spare slot
- [ ] Our kernel in the main slot, Linux in the spare

## Whenever we feel like it

- [ ] More games, photo slideshow, night mode
- [x] Settings: a smooth picture without tearing, or the quickest answer to a touch
- [ ] More settings: brightness, 12/24 hour
- [ ] Faster 2048 (28 ms a full redraw), drawing on all four cores
- [ ] Start the right way up at once, not turned a second later
- [ ] Clear out Frameo's leftover files
