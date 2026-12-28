"""Writes a partition's own backup back over USB recovery mode (2207:310D).

This CHANGES the frame. Only partitions in WRITABLE are accepted, and the loader
area and uboot must never be added. Run from the repo root, in this order:
  python tools-src/rkrestore.py before
  python tools-src/rkrestore.py write 12-radical_update
  python tools-src/rkrestore.py after
"""
import ctypes as C
import hashlib
import json
import os
import re
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rkread as rk  # noqa: E402

WRITABLE = {"12-radical_update"}
WRITE_LBA = 0x15
SHIFT = 0x2000  # recovery mode numbers sectors from the partition table
STATE = os.path.join(os.path.dirname(rk.BACKUP), "build", "restore-before.json")
MB = 2048
GUARDS = {  # name: (recovery-mode sector, count). Everything that could be hit by a wrong address.
    "partition table": (0, 4 * MB), "uboot": (0x2000, 4 * MB), "misc": (0x4000, 4 * MB),
    "resource": (0x6000, 16 * MB), "kernel": (0xE000, 12 * MB), "boot": (0x14000, 12 * MB),
    "recovery": (0x1A000, 32 * MB), "metadata start": (0x8A000, 1 * MB), "kpanic": (0x92000, 4 * MB),
    "system start": (0x94000, 2 * MB), "system end": (0x294000 - 8 * MB, 8 * MB),
    "userdata start": (0x2B4000, 8 * MB),
}


def connect():
    fr = rk.Frame()
    try:
        fr.command(rk.READY)
    except IOError:
        fr.clear()
        fr.command(rk.READY)
    return fr


def table(fr):
    """name -> (sector, count) from the partition table on the frame itself."""
    text = fr.read(0, 8)
    if text[:4] != b"PARM":
        sys.exit("Sector 0 is not the partition table. Nothing written.")
    return {m[2].decode(): (int(m[1], 16), int(m[0], 16))
            for m in re.findall(rb"0x([0-9a-fA-F]+)@0x([0-9a-fA-F]+)\((\w+)\)", text)}


def hashes(fr):
    out = {}
    for name, (start, count) in GUARDS.items():
        out[name] = hashlib.md5(fr.read(start, count)).hexdigest()
    return out


def write_chunk(fr, sector, data):
    fr.tag += 1
    count = len(data) // rk.SECTOR
    req = struct.pack("<4sIIBBB", b"USBC", fr.tag, len(data), 0, 0, 10)
    req += struct.pack(">BBIBH7x", WRITE_LBA, 0, sector, 0, count)
    for part in (req, data):
        got = rk.W.ULONG()
        if not rk.usb.WinUsb_WritePipe(fr.h, fr.epout, part, len(part), C.byref(got), None) or got.value != len(part):
            raise IOError("send failed at sector %#x, error %d" % (sector, C.get_last_error()))
    sig, tag, _, status = struct.unpack("<4sIIB", fr._recv(13))
    if sig != b"USBS" or tag != fr.tag or status:
        raise IOError("frame rejected the write at sector %#x, status %d" % (sector, status))


def write(name):
    if name not in WRITABLE:
        sys.exit("%s is not on the allowed list. Nothing written." % name)
    if not os.path.exists(STATE):
        sys.exit("Run 'before' first. Nothing written.")
    with open(rk.saved(name), "rb") as f:
        data = f.read()
    with open(os.path.join(rk.BACKUP, "VERIFIED.txt")) as f:
        if "%s *%s.img" % (hashlib.md5(data).hexdigest(), name) not in f.read():
            sys.exit("The backup file does not match its verified checksum. Nothing written.")
    fr = connect()
    start, count = table(fr).get(name.split("-", 1)[1], (0, 0))
    if start != rk.START[name] - SHIFT or count * rk.SECTOR != len(data):
        sys.exit("The frame's partition table disagrees about where this goes. Nothing written.")
    print("target: sector %#x, %d MB" % (start, count // MB))

    mid = count // 2
    piece = data[mid * rk.SECTOR:(mid + rk.CHUNK) * rk.SECTOR]
    write_chunk(fr, start + mid, piece)
    if fr.read(start + mid, rk.CHUNK) != piece:
        sys.exit("The first 16 KB did not read back correctly. Stopped there.")
    print("first 16 KB written and read back")

    t = time.time()
    step = rk.CHUNK * rk.SECTOR
    for off in range(0, len(data), step):
        write_chunk(fr, start + off // rk.SECTOR, data[off:off + step])
    print("all %d MB written in %.1fs" % (count // MB, time.time() - t))


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    if what == "write" and len(sys.argv) == 3:
        return write(sys.argv[2])
    if what not in ("before", "after"):
        sys.exit(__doc__)
    fr = connect()
    print("table says radical_update is at %#x, %#x sectors" % table(fr)["radical_update"])
    now = hashes(fr)
    if what == "before":
        with open(STATE, "w") as f:
            json.dump(now, f, indent=1)
        print("recorded %d areas" % len(now))
        return
    with open(STATE) as f:
        old = json.load(f)
    bad = [n for n in GUARDS if old[n] != now[n]]
    for n in GUARDS:
        print("  %-16s %s" % (n, "CHANGED" if n in bad else "unchanged"))
    sys.exit("CHANGED: " + ", ".join(bad) if bad else 0)


if __name__ == "__main__":
    main()
