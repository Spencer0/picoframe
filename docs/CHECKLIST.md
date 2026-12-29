# picoframe checklist

In order. Each step is tried from the spare slot before it counts as done.

## Our kernel can replace Linux when these are done

- [x] Starts without Linux: screen, touch, all five apps
- [x] Touch answered in 3 to 6 ms for presses
- [x] Our own power-on picture
- [ ] **Storage**: scores and settings survive power-off *(saving and loading work on the frame; next: pull the plug)*
- [x] **USB link**: Weather and the right time from the PC, with adb and nothing to install
- [ ] Code over the USB link; new versions without going back to Linux
- [ ] **A way back on the frame**: start Linux from the spare slot with a button, no PC needed
- [ ] **Try it for a few days** from the spare slot; check the flip, the power button and pulling the plug
- [ ] **Ours starts first**: our kernel in the main slot, Linux in the spare

## Faster and nicer

- [ ] 2048: get full-screen redraws under the 28 ms measured
- [ ] Start the right way up at once, not turned a second later
- [ ] Use the other three processor cores for drawing
- [x] Processor at 1008 MHz, up from 600
- [x] Test runs that come back to Linux by themselves

## Without a PC

- [ ] **Wi-Fi**: take the firmware out of the backup, start the chip, find networks, join one (WPA2), then internet.
      The biggest and least certain job
- [ ] Time and weather straight from the internet
- [ ] Settings screen: Wi-Fi, brightness, 12/24 hour

## Fun

- [ ] More games
- [ ] Photo slideshow
- [ ] Night mode that dims by the clock
- [ ] Clear out Frameo's leftover files
