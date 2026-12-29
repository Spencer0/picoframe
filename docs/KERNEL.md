# Our own kernel

**Status: starts at power-on since 29 Dec 2026, from the main slot.** The Linux version is in the
spare (`recovery`) slot, for when something goes wrong. 1.8 MB with every
app, against 6.8 MB for the maker's Linux alone.

```powershell
python -I tools-src\mkkernel.py test    # run it on this PC, with faults too
.\loop\fr.ps1 kernel-check              # build it and check the slot, writing nothing
.\loop\fr.ps1 kernel                    # WRITES it to the main slot and starts it. `try` it first
python -I tools-src\mkkernel.py try     # build it and start it from memory in 2 s, writing nothing
.\loop\fr.ps1 kernel-test 45           # WRITES it, runs it 45 s with a drawing test, comes back, prints its log
.\loop\fr.ps1 kernel-log                # afterwards: what it did
```

The first thing the kernel does is say what starts if it fails (`aim` in `frame.c`):

- **The system in the main slot fails:** Linux, from the spare slot. A fetched, stored or trial system
  fails: the one in the main slot. A crash shows itself for 12 seconds first, a touch chip that does
  not answer gets 30, and a hang is ended by the watchdog.
- **To go to Linux:** hold the screen for 4 seconds for the report and 4 more to leave, or hold the power button.
- **To come back from Linux:** pull the plug and put it back, or `adb reboot`.
- `kernel` writes the main slot only while Linux runs from the spare (`loop/slot.sh` checks).
- The main slot is 12 MB, so our image has an empty ramdisk: 2 MB in all.

Seen on the frame: a build made to hang ended up in the spare slot, both before and after the swap.
`KERNEL_FLAGS=-DHANG_AT=5000000` with `mkkernel.py try` makes one. Run `mkkernel.py` again after it.

## What works

| Part | State |
| --- | --- |
| Screen, touch, opening apps, the report screen | seen working on the frame |
| Turning over | the motion sensor answers on the frame, at 0x27 where Linux finds it at 0x26 (we try both). The picture turns too |
| Power button, watchdog, crash screen | only tested in the emulator, against a model of the chips |
| Storage | saves scores and settings. Saving, and loading after a restart, seen in the frame's log; not yet tried by pulling the plug |
| Clock | the last time saved, or when the image was built if later. Loses the time spent switched off |
| USB | the PC sees an adb device named `picoframe`. Weather and the time through the bridge seen on the frame. Code works too: Claude on the PC can rebuild this system from the frame, see AGENT.md |
| Wi-Fi | joins a network with a password (WPA2), and goes on the internet: DHCP, DNS, TCP, TLS 1.3, HTTP |
| Browser | text and links, no pictures or scripts. Hacker News comes in 0.3 s |
| Updating itself | fetches a system from GitHub and starts it from memory: [CLAUDE_ON_GITHUB.md](CLAUDE_ON_GITHUB.md) |
| Processor speed | 1008 MHz as in Linux, up from U-Boot's 600. 889 pictures in 33 s on the frame, all identical |
| Other three cores | not used |

The emulator proves our logic, not the maker's hardware. `os/kernel/model.c` is written from
the same reading of the maker's code as the drivers, so a misreading would pass in both.
Its speeds mean nothing for the frame.

## Wi-Fi

`os/kernel/wifi.c` runs the chip, a Rockchip RK915. It stays off until asked:

```powershell
adb -s picoframe shell wifi         # the first time starts it; then what it is doing, and the networks it saw
adb -s picoframe shell wifi scan    # look again; ask with `wifi` two seconds later
```

- **Wiring**, from the maker's hardware description: SD controller at 0x10218000 (the same kind as storage), clocks
  CRU+0xd8 bit 13 and CRU+0xe4 bit 11, reset CRU+0x124 bit 2, speed CRU+0x74. Pins GPIO0 A3 and GPIO1 A0, A1, A2,
  A4, A5. GPIO1 B0 switches its power, GPIO2 C1 goes high when it has something for us. We run the bus at 12 MHz; Linux at 50.
- **Its program** is the maker's: `tools-src/wififw.py` takes it from the backup into `build/wifi_fw.bin`. Keep it out of git.
- **Measured on the frame:** running 0.6 s after switching on, a scan of 13 channels in 1.4 s. 8 scans of 8 worked, and
  it starts again after a restart with the chip on. A step takes 0.3 ms at most, and once 15 ms while starting.
- **Source of the protocol:** [stolen/rk915](https://github.com/stolen/rk915), a port of the maker's Linux driver, GPL-2.0.
  `wifi.c` follows it closely, so it is GPL-2.0 too, and so is a kernel built with it.
- **Under Linux** the maker's `rk915.ko` works with this same chip: `insmod /system/lib/modules/rk915.ko`, then
  `ifconfig wlan0 up`. Useful to compare with.
- **Joining** is `os/kernel/join.c`; the chip only does the radio and the encryption. Say hello, ask to join, then the four
  WPA2 messages. A network is retried after 2, 4, 8 and so on to 60 s when it goes away, and at every start.
  The maths is in `os/core/crypto.c`. It joins open and WPA2 (AES) networks, not WPA3-only ones or ones that insist on
  protected management frames.
- **The password** is typed in Settings and never stored or logged: while that screen is open the log leaves out where
  touches land. The key made from it is saved on the chip, unencrypted, so whoever has the frame can get on the network.
- **Seen on the frame:** connected to a real router 50 ms after starting to join. A wrong
  password is turned down after about 8 s. The first try after a restart is sometimes sent away, the next one works.
- **Still there?** Once we are on, the chip keeps the network's beacons to itself, so their absence means nothing. We send
  an empty frame every 8 s and look at whether it is confirmed; five misses in a row count as gone.

## Internet

`os/kernel/net.c` has the address (DHCP), names (DNS), TCP and the time (SNTP); `os/core/tls.c` and
`cipher.c` the secure connections, `http.c` the requests, `web.c` the browser. All our own.

- TLS 1.3 only, with ChaCha20-Poly1305 and X25519. Certificates are checked against 143 authorities in
  `roots.bin` (made by `tools-src/roots.py`), with their names and dates. A server that only knows TLS 1.2 is refused.
- The random numbers come from when each radio message and touch arrived, to the processor's cycle. We
  have not found out whether this chip has a source of its own.
- Nobody outside has reviewed this code. Fine for reading and for a key to one repository; not for a bank.
- Names ending in `.local` are asked of the home network itself (mDNS, 224.0.0.251). `_hue._tcp.local` is the
  address of a Hue Bridge, however often it moves. `os/core/hue.c` then talks to it with its first, unencrypted
  interface (`/api`). The key it hands out is saved on the chip, unencrypted, and is never logged.
- Everything is polled: one step of a connection takes at most 30 ms, the signature checks being the longest.
- `adb shell place 47.6 -122.3 Name` tells the frame where it is. From then on it fetches the weather itself, every
  half hour and not during a game, and sets its clock to the time zone of that place. The place is saved on the chip.
- `adb shell get URL` fetches a page and logs how that went. 1.4 MB from GitHub took 1.6 s.

## Starting another system

`plat_run` in `kernel.c` checks one (header, size, checksum), hands it the time, and starts it. One built with
`mkkernel.py public` has zeros where the makers' programs for the touch and Wi-Fi chips go; it gets a copy of
those we run with. The Code app comes back open. `adb exec-in run` does the same with one sent over USB.

`arith.c` has the 64-bit arithmetic that compilers ask for by name, so clang and lld are all a build needs.

## USB

`os/kernel/usb.c` runs the controller (Synopsys DWC2 at 0x10180000) and speaks just enough adb for
the PC's own `adb` and `bridge/bridge.py` to work unchanged, with no driver to install.

```powershell
adb shell log              # everything our kernel has noted so far
adb shell touch 1000 350   # press the screen there (1280 x 800)
adb exec-out shot          # the picture as it is drawn: 800 x 1280, 4 bytes a dot, on its side
adb shell linux            # restart into Linux; "again" or adb reboot restarts our kernel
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
- There is room for 15 names of at most 1024 bytes each. More are not saved, and the log says so.
- **A system fetched from GitHub** goes to one of two places from sector 4096 of that area, 60 s after it
  started, a block at a time. It is read back, and only then signed. The system in the startup slot
  looks there first thing and starts the newest that is newer than itself. It counts the starts, and
  the count goes back to zero after a minute, so one that keeps failing is given up after three.
- What `mkkernel.py try` sends is not stored.
- A proper restart leaves the log there too: `loop\fr.ps1 kernel-log`.

## Quick touch

- **The maker's touch code is slow on purpose.** Run by itself in the emulator, it held back
  the first two readings of a movement and then stayed several behind. We read the chip
  directly instead. Its positions are the screen's divided by 1.25, the same way round.
- An answer to a touch is drawn straight into the picture on show, without waiting for the
  next of the panel's 34 frames a second. Animations do wait, so they do not tear.
  **Smooth picture** in Settings makes touches wait too: no tearing, up to 30 ms later.
- **Measured on the frame:** presses are answered in 3 to 6 ms, counted from when the touch chip
  reports. Two answers that redrew the whole screen took 28 ms.
- Only the pressed card or button is redrawn (`gfx_clip`).

## Facts, from the maker's kernel in our backup

- U-Boot loads us at 0x60408000. We move to 0x70000000. RAM is 1 GB from 0x60000000.
- Restart: PMU+0x38 = 0x5242c300 (normal; ...03 recovery, ...01 loader; the watchdog leaves it alone), PMU+0x3c = 0,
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
