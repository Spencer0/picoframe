"""Takes the touch chip's program out of this frame's own backup, for our kernel.

The chip forgets it whenever power is off, and only the maker's Linux has a copy:
  python -I tools-src/touchfw.py      writes build/touch_fw.bin
"""
import hashlib
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE, TABLE, COUNT = 0xC0008000, 0xC08B2FCC, 4983  # GSL3673_FW in /proc/kallsyms, and its length in gsl_load_fw


def lzo1x(src, size):
    out, i, t = bytearray(), 0, 0

    def more(first):
        nonlocal i
        n = 0
        while not src[i]:
            n += 255
            i += 1
        i += 1
        return n + first + src[i - 1]

    def copy(dist, n):
        at = len(out) - dist
        if at < 0:
            sys.exit("Damaged kernel.")
        for k in range(n):
            out.append(out[at + k])

    state = 0  # literals just copied: 0 none, 1 to 3 a few, 4 many
    if src[0] > 17:
        n = src[0] - 17
        i = 1 + n
        out += src[1:i]
        state = 4 if n > 3 else n
    while True:
        t = src[i]
        i += 1
        if t < 16:
            if not state:
                n = (t or more(15)) + 3
                out += src[i:i + n]
                i += n
                state = 4
                continue
            d = src[i]
            i += 1
            copy((0x801 if state == 4 else 1) + (t >> 2) + (d << 2), 3 if state == 4 else 2)
            k = t & 3
        elif t >= 64:
            d = src[i]
            i += 1
            copy(1 + ((t >> 2) & 7) + (d << 3), (t >> 5) + 1)
            k = t & 3
        else:
            n = t & (31 if t >= 32 else 7)
            n = (n or more(31 if t >= 32 else 7)) + 2
            d = src[i] | src[i + 1] << 8
            i += 2
            if t >= 32:
                copy(1 + (d >> 2), n)
            else:
                far = ((t & 8) << 11) + (d >> 2)
                if not far:
                    if len(out) != size:
                        sys.exit("Damaged kernel.")
                    return bytes(out)
                copy(far + 0x4000, n)
            k = d & 3
        out += src[i:i + k]
        i += k
        state = k


def vmlinux(z):
    """Unpacks only as far as the table needs."""
    want = TABLE - BASE + COUNT * 8
    at = z.index(b"\x89LZO\0\r\n\x1a\n", z.index(b"\x89LZO") + 1) + 9
    version = struct.unpack(">H", z[at:at + 2])[0]
    at += 4 + (2 if version >= 0x940 else 0) + 1 + (1 if version >= 0x940 else 0)
    flags = struct.unpack(">I", z[at:at + 4])[0]
    at += 4 + 8 + (4 if version >= 0x940 else 0)
    at += 1 + z[at] + 4
    out = bytearray()
    while len(out) < want:
        size, packed = struct.unpack(">II", z[at:at + 8])
        at += 8 + 4 * bool(flags & 1) + 4 * bool(flags & 0x100)
        if packed < size:
            at += 4 * bool(flags & 2) + 4 * bool(flags & 0x200)
        out += z[at:at + size] if packed == size else lzo1x(z[at:at + packed], size)
        at += packed
    return bytes(out)


def main():
    with open(os.path.join(ROOT, "firmware-backup", "06-recovery.img"), "rb") as f:
        img = f.read()
    size, page = struct.unpack("<I", img[8:12])[0], struct.unpack("<I", img[36:40])[0]
    k = vmlinux(img[page:page + size])
    rows = [struct.unpack("<II", k[TABLE - BASE + i * 8:TABLE - BASE + i * 8 + 8]) for i in range(COUNT)]
    out = b""
    for i in range(0, COUNT, 33):
        part = rows[i:i + 33]
        if part[0][0] != 0xF0 or [r for r, _ in part[1:]] != list(range(0, 128, 4)):
            sys.exit("This is not the touch program I expected.")
        out += b"".join(struct.pack("<I", v) for _, v in part)
    with open(os.path.join(ROOT, "build", "touch_fw.bin"), "wb") as f:
        f.write(out)
    print("build/touch_fw.bin: %d pages, md5 %s" % (len(out) // 132, hashlib.md5(out).hexdigest()))


main()
