# Getting the frame back to stock

Status on 2026-12-28: **the way in is proven, the restore is not.**
Do not write to any partition until every box below is ticked.

- [x] Full firmware backup, every piece matching the frame
- [x] The frame enters USB loader mode, and the PC sees it
- [ ] Frame returns to Android after a power cycle from loader mode
- [ ] PC can *read* a partition in loader mode, and it matches the backup
- [ ] PC can *write* a partition's own backup back to it (start with `misc`, which is blank)
- [ ] Maskrom mode reached (the fallback if the bootloader itself is damaged)

## What we tested

`adb reboot loader` from running Android. About 3 seconds later Windows saw:

    USB\VID_2207&PID_310D&REV_0100    (problem: CM_PROB_FAILED_INSTALL, no driver)

`2207` is Rockchip. In Android the same frame is `2207:0006`. It stayed in this
mode for at least 60 seconds. No write commands were sent.

What this does not show: that the PC can read or write anything in this mode.
Windows needs a driver and we need a Rockchip tool first. We also have not
confirmed whether the mode is "loader" or "maskrom"; the tool reports that.

## Leaving loader mode

Unplug USB and the power plug, wait ten seconds, reconnect power, then USB.
Do not press the Reset button: what it does is untested.

## What is needed for the next step

| Item | Source | Size |
|---|---|---|
| `xrock-windows-v1.1.2.7z` | github.com/xboot/xrock, release v1.1.2 | 5.9 MB |
| `zadig-2.9.exe` (installs the WinUSB driver for `2207:310D`) | github.com/pbatard/libwdi, release v1.5.1 | 5.3 MB |

xrock's README covers RK3128, a close relative, but does not name RK3126, so
support is unconfirmed. It also warns that some bootloaders only allow reading
the first 32 MB in this mode. Beyond that limit they return `0xCC` filler, so
always compare a read with the backup.

Safe commands: `ready`, `version`, `capability`, `flash`, `flash read`, `reset`.
**Never run** `upgrade`, `flash erase`, `flash write`, `sn <string>` or
`vs write` without deciding to first: they change the frame.

Never insert a Rockchip "upgrade" SD card. It can rewrite the frame by itself.

## Partition map

From the kernel command line, in 512-byte sectors. The parameter block sits at
physical sector 0x2000 in our backup, and 8 MB precede partition 1, so the
**physical sector should be the offset below plus 0x2000** (uboot: 0x4000).
Tools differ on which numbering they use. Confirm with
`/sys/block/mmcblk0/mmcblk0pN/start` and a matching read before any write.

| # | Name | Offset | Size |
|---|---|---|---|
| 1 | uboot | 0x002000 | 4 MB |
| 2 | misc | 0x004000 | 4 MB |
| 3 | resource | 0x006000 | 16 MB |
| 4 | kernel | 0x00E000 | 12 MB |
| 5 | boot | 0x014000 | 12 MB |
| 6 | recovery | 0x01A000 | 32 MB |
| 7 | backup | 0x02A000 | 64 MB |
| 8 | cache | 0x04A000 | 128 MB |
| 9 | metadata | 0x08A000 | 16 MB |
| 10 | kpanic | 0x092000 | 4 MB |
| 11 | system | 0x094000 | 1 GB |
| 12 | radical_update | 0x294000 | 64 MB |
| 13 | userdata | 0x2B4000 | rest |

## The backup

In `firmware-backup/`, ignored by git because it is large vendor firmware.
**It exists only on this PC**, so copy it somewhere else too. `VERIFIED.txt` has
the checksums. `verify.txt` has false MISMATCH lines, explained there.
`kernel` starts with `KRNL`; `boot` and `recovery` start with `ANDROID!`.
