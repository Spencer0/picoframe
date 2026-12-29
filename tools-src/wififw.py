"""Takes the Wi-Fi chip's program out of this frame's own backup, for our kernel.

The chip forgets it whenever power is off. It is the maker's, so it stays out of git:
  python -I tools-src/wififw.py       writes build/wifi_fw.bin: program, patch, radio settings
"""
import hashlib
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WANT = {b"rk915_fw.bin": 48056, b"rk915_patch.bin": 16716, b"rk915.ko": 3851433}
RADIO = 369  # bytes of radio settings the driver sends, most of them unused


class Ext4:
    """Just enough to read files by name from the backup of the `system` partition."""

    def __init__(self, path):
        self.f = open(path, "rb")
        s = self.at(1024, 1024)
        if s[56:58] != b"\x53\xef":
            sys.exit("This is not the system partition I expected.")
        self.block = 1024 << struct.unpack_from("<I", s, 24)[0]
        self.per_group = struct.unpack_from("<I", s, 40)[0]
        self.inode_size = struct.unpack_from("<H", s, 88)[0]
        self.groups = struct.unpack_from("<I", s, 20)[0] + 1
        self.desc = struct.unpack_from("<H", s, 254)[0] if struct.unpack_from("<I", s, 96)[0] & 0x80 else 32

    def at(self, where, n):
        self.f.seek(where)
        return self.f.read(n)

    def pieces(self, node):
        _, n, _, depth, _ = struct.unpack_from("<HHHHI", node)
        for i in range(n):
            a, b, c, d = struct.unpack_from("<IHHI", node, 12 + 12 * i)
            if depth:
                yield from self.pieces(self.at(struct.unpack_from("<I", node, 16 + 12 * i)[0] * self.block, self.block))
            else:
                yield a, b & 0x7FFF, d

    def read(self, number):
        g, i = divmod(number - 1, self.per_group)
        table = struct.unpack_from("<I", self.at(self.groups * self.block + g * self.desc, self.desc), 8)[0]
        node = self.at(table * self.block + i * self.inode_size, self.inode_size)
        size = struct.unpack_from("<I", node, 4)[0]
        out = bytearray(size + self.block)
        if struct.unpack_from("<I", node, 32)[0] & 0x80000:
            for a, n, d in self.pieces(node[40:100]):
                out[a * self.block:(a + n) * self.block] = self.at(d * self.block, n * self.block)
        else:
            blocks = list(struct.unpack_from("<13I", node, 40))
            if blocks[12]:
                blocks[12:] = struct.unpack("<%dI" % (self.block // 4), self.at(blocks[12] * self.block, self.block))
            for a, d in enumerate(blocks):
                if d and a * self.block < size:
                    out[a * self.block:(a + 1) * self.block] = self.at(d * self.block, self.block)
        return bytes(out[:size])

    def find(self, path):
        number = 2
        for name in path:
            d, i, number = self.read(number), 0, 0
            while i + 8 <= len(d) and not number:
                n, step, size = struct.unpack_from("<IHB", d, i)
                if n and d[i + 8:i + 8 + size] == name:
                    number = n
                if step < 8:
                    break
                i += step
            if not number:
                sys.exit("Not in the backup: " + b"/".join(path).decode())
        return self.read(number)


def main():
    fs = Ext4(os.path.join(ROOT, "firmware-backup", "11-system.img"))
    fw, patch, driver = (fs.find([b"etc", b"firmware", n]) for n in WANT)
    if [len(fw), len(patch), len(driver)] != list(WANT.values()):
        sys.exit("The Wi-Fi files are not the ones I expected.")
    # The radio settings for this frame sit in the driver as text; the driver fills up with ff.
    text = re.search(rb"0020400024021002[0-9A-F]{172}", driver)
    if not text:
        sys.exit("The radio settings are not where I expected.")
    radio = bytes.fromhex(text[0].decode())
    radio += b"\xff" * (RADIO - len(radio))
    out = fw + patch + radio
    with open(os.path.join(ROOT, "build", "wifi_fw.bin"), "wb") as f:
        f.write(out)
    print("build/wifi_fw.bin: %d bytes, md5 %s" % (len(out), hashlib.md5(out).hexdigest()))
    if sys.argv[1:] == ["show"]:
        print(radio[:94].hex(" "))


main()
