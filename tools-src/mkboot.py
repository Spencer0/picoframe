"""Builds build/frameos.img: a recovery-slot image that starts straight into our program.

Kernel, hardware description, init and adbd come unchanged from the frame's own
recovery image in firmware-backup/. Everything else in it is ours.
  python tools-src/mkboot.py          build it (needs build/app-os from loop/fr.ps1)
  python tools-src/mkboot.py test     check the packer by rebuilding the original
"""
import glob
import gzip
import hashlib
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STOCK = os.path.join(ROOT, "firmware-backup", "06-recovery.img")
OUT = os.path.join(ROOT, "build", "frameos.img")
PAGE = 16384
SLOT = 32 * 1024 * 1024
KEEP = ["init", "sbin/adbd", "sbin/ueventd", "ueventd.rc", "ueventd.rk30board.rc", "file_contexts", "property_contexts",
        "seapp_contexts", "sepolicy", "service_contexts", "selinux_version",
        # Enough for a shell if the system partition will not mount.
        "system/bin/sh", "system/bin/toolbox", "system/bin/linker"]


def unpack(img):
    if img[:8] != b"ANDROID!":
        sys.exit("The recovery backup is not a startup image.")
    ks, _, rs, _, ss, _, _, page = struct.unpack("<8I", img[8:40])
    if page != PAGE:
        sys.exit("Unexpected page size.")
    parts, at = [], PAGE
    for n in (ks, rs, ss):
        parts.append(img[at:at + n])
        at += (n + PAGE - 1) // PAGE * PAGE
    return parts


def pack(stock, kernel, ramdisk, second):
    """Same header as the original, with the new sizes and the checksum U-Boot expects."""
    head = bytearray(stock[:608])
    for at, part in ((8, kernel), (16, ramdisk), (24, second)):
        struct.pack_into("<I", head, at, len(part))
    h = hashlib.sha1()
    for part in (kernel, ramdisk, second):
        h.update(part + struct.pack("<I", len(part)))
    h.update(head[32:576])
    head[576:608] = h.digest() + bytes(12)
    return b"".join(p + bytes(-len(p) % PAGE) for p in (bytes(head), kernel, ramdisk, second))


def read_cpio(c):
    files, at = {}, 0
    while True:
        if c[at:at + 6] != b"070701":
            sys.exit("Damaged file list in the recovery backup.")
        f = [int(c[at + 6 + 8 * i:at + 14 + 8 * i], 16) for i in range(13)]
        name = c[at + 110:at + 109 + f[11]].decode()
        data = (at + 110 + f[11] + 3) & ~3
        if name == "TRAILER!!!":
            return files
        files[name] = (f[1], c[data:data + f[6]])
        at = (data + f[6] + 3) & ~3


def write_cpio(files):
    out = bytearray()
    for i, (name, (mode, data)) in enumerate(list(files.items()) + [("TRAILER!!!", (0o644, b""))]):
        f = [300000 + i, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name) + 1, 0]
        out += b"070701" + b"".join(b"%08x" % v for v in f) + name.encode() + b"\0"
        out += bytes(-len(out) % 4) + data
        out += bytes(-len(out) % 4)
    return bytes(out)


def main():
    with open(STOCK, "rb") as f:
        stock = f.read()
    kernel, ramdisk, second = unpack(stock)
    if sys.argv[1:] == ["test"]:
        again = pack(stock, kernel, ramdisk, second)
        old = read_cpio(gzip.decompress(ramdisk))
        ok = again == stock[:len(again)] and not stock[len(again):].strip(b"\0") and read_cpio(write_cpio(old)) == old
        print("packer rebuilds the original image exactly" if ok else "FAILED: the packer output differs")
        sys.exit(not ok)

    old = read_cpio(gzip.decompress(ramdisk))
    new = {d: (0o40755, b"") for d in ("data", "dev", "os", "proc", "sbin", "sys", "system", "system/bin", "system/lib", "tmp")}
    for name in KEEP + [n for n in old if n.startswith("system/lib/lib")]:
        new[name] = old[name]
    props = old["default.prop"][1].decode("utf-8").split("\n")
    ours = {"ro.secure": "0", "ro.debuggable": "1", "ro.adb.secure": "1", "ro.frameos": "1"}
    props = [p for p in props if p.split("=")[0].strip() not in ours] + ["%s=%s" % kv for kv in ours.items()] + [""]
    new["default.prop"] = (0o100644, "\n".join(props).encode("utf-8"))

    def add(name, mode, path):
        with open(path, "rb") as f:
            new[name] = (mode, f.read())
    add("init.rc", 0o100750, os.path.join(ROOT, "os", "boot", "init.rc"))
    add("os/run.sh", 0o100755, os.path.join(ROOT, "os", "boot", "run.sh"))
    add("os/app", 0o100755, os.path.join(ROOT, "build", "app-os.stripped"))
    add("sbin/su", 0o100755, os.path.join(ROOT, "build", "su"))
    # Only this PC may use adb, as in Android.
    add("adb_keys", 0o100640, os.path.expanduser("~/.android/adbkey.pub"))
    for name in ("init.rc", "os/run.sh"):
        if b"\r" in new[name][1]:
            sys.exit("%s has Windows line endings." % name)

    img = pack(stock, kernel, gzip.compress(write_cpio(new), 9, mtime=0), second)
    if len(img) > SLOT:
        sys.exit("Too big for the slot.")
    k, r, s = unpack(img)
    if (k, s) != (kernel, second) or read_cpio(gzip.decompress(r)) != new:
        sys.exit("The image does not read back correctly.")
    with open(OUT, "wb") as f:
        f.write(img)
    print("%s: %.1f MB (original %.1f MB), md5 %s" % (os.path.relpath(OUT, ROOT), len(img) / 1e6,
          len(pack(stock, kernel, ramdisk, second)) / 1e6, hashlib.md5(img).hexdigest()))


if __name__ == "__main__":
    main()
