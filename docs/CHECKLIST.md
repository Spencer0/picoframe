# picoframe checklist

In order. Each step is tried from the spare slot before it counts as done.

## Our kernel can replace Linux when these are done

- [x] Starts without Linux: screen, touch, all five apps
- [x] Touch answered in 3 to 6 ms for presses
- [x] Our own power-on picture
- [ ] **Storage**: scores and settings survive power-off *(saving and loading work on the frame; next: pull the plug)*
- [x] **USB link**: Weather and the right time from the PC, with adb and nothing to install
- [x] New versions started over USB in 2 seconds, without Linux and without writing to the chip
- [ ] Code over the USB link *(works up to signing in: run `python bridge/bridge.py login` on the PC)*
- [x] A Linux card on the home screen: two taps restart into it
- [ ] The same card, once ours is in the main slot: start Linux from the spare
- [ ] **Try it for a few days** from the spare slot; check the power button and pulling the plug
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
