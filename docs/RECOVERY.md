# Getting the frame back to stock

Status on 2026-12-28: **reading, restarting and writing one blank partition back all work.**
Never write to `uboot` or the loader area before it.

- [x] Full firmware backup, every piece matching the frame
- [x] The frame enters USB recovery mode, and the PC sees it
- [x] PC can read firmware in that mode, and it matches the backup
- [x] PC can restart the frame back into Android from that mode
- [x] PC can write a partition's own backup back (`radical_update`, 64 MB, blank), with every
      other area we fingerprinted unchanged
- [ ] A write that visibly *changes* data, then a restore that undoes it
- [ ] Maskrom mode reached (the fallback if the bootloader itself is damaged)

## Everyday use

| Do this | Command |
|---|---|
| Enter recovery mode from Android | `adb reboot loader` |
| Check the connection | `python tools-src/rkread.py ready` |
| Compare samples of every piece with the backup | `python tools-src/rkread.py check` |
| Compare one whole piece | `python tools-src/rkread.py full 05-boot` |
| Restart into Android | `python tools-src/rkread.py restart` |

If restarting from the PC fails, unplug USB and power, wait ten seconds, then
reconnect power and USB. Do not press Reset: what it does is untested.

## What we tested

- The frame shows up as `2207:310D` about 3 seconds after `adb reboot loader`
  (`2207:0006` in Android). It reports its chip as `312A`.
- `01-uboot`, `04-kernel`, `05-boot` and `06-recovery` were read back in full
  and match the backup exactly. For the other partitions we compared 32 KB at
  the start, middle and end.
- Only the first sectors of `cache` and `metadata` differ. Expected: Android
  mounts both read-write.
- Reads past 32 MB work, up to the end of `radical_update`.
- Restarting from the PC works; adb was back 14 seconds later.

All of this relies on a working bootloader. If `uboot` or the loader area before
it is damaged, only maskrom mode could help, and we have not reached that yet.
**So never write to those two areas.**

## The restore test

`tools-src/rkrestore.py` wrote the 64 MB `radical_update` backup back in 5.2 s
(about 12 MB/s). It read back identical, and 12 other areas were unchanged: the
partition table, `uboot`, `misc`, `resource`, `kernel`, `boot`, `recovery` and
`kpanic` in full, plus parts of `metadata`, `system` and `userdata`.

We chose `radical_update` over `misc` because an address mistake of one table
offset (0x2000 sectors) in its middle still lands on blank space.

**What it does not prove:** we wrote zeros over zeros, so a write the frame
accepted but quietly ignored would look the same. Before replacing `recovery` or
`boot`, write a known pattern to `radical_update`, read it back, then restore it.

`rkrestore.py` only accepts partitions listed in `WRITABLE`. It checks the backup's
checksum and the frame's own partition table before writing anything.

## Tools

- **Driver:** WinUSB for `2207:310D`, installed with Zadig 2.9. Normal adb is unaffected.
- **`tools-src/rkread.py`:** ours, read-only. It has no write or erase code.
- **`tools-src/rkrestore.py`:** ours, writes backups back. See above.
- **xrock 1.1.2** (`tools/`, not in git): `ready` and `version` work. **Do not run
  `capability`**: this bootloader rejects it and every later xrock command fails.
  `rkread.py` clears that state. xrock can write, so `flash read` and
  `flash write` with it are untested here.

Never run xrock's `upgrade`, `flash erase`, `flash write`, `sn <string>` or
`vs write` without deciding to first. Never insert a Rockchip "upgrade" SD card:
it can rewrite the frame by itself.

## Partition map

From the kernel command line, in 512-byte sectors. **Recovery mode uses the
offsets below as they are** (tested by reading). On the frame's own disk
(`/dev/block/mmcblk0`) add 0x2000. Recovery-mode sector 0 is therefore the
partition table, and the first 4 MB of the disk was not read this way.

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
