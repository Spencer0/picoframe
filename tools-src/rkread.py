"""Read-only client for the frame's Rockchip USB recovery mode (2207:310D).

It can only send the opcodes in ALLOWED: there is no write or erase code here.
Needs the WinUSB driver (Zadig). Usage, from the repo root:
  python tools-src/rkread.py ready
  python tools-src/rkread.py check            compare samples with firmware-backup
  python tools-src/rkread.py full NAME        compare one whole piece, e.g. 05-boot
  python tools-src/rkread.py restart          restart the frame normally
"""
import ctypes as C
import hashlib
import os
import struct
import sys
import time
import winreg
from ctypes import wintypes as W

READY, READ_LBA, CHIP_INFO, RESTART = 0x00, 0x14, 0x1B, 0xFF
ALLOWED = {READY, READ_LBA, CHIP_INFO, RESTART}
SECTOR = 512
CHUNK = 32  # sectors per request
BACKUP = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "firmware-backup")

k32 = C.WinDLL("kernel32", use_last_error=True)
usb = C.WinDLL("winusb", use_last_error=True)
k32.CreateFileW.restype = W.HANDLE
k32.CreateFileW.argtypes = [W.LPCWSTR, W.DWORD, W.DWORD, C.c_void_p, W.DWORD, W.DWORD, W.HANDLE]
usb.WinUsb_Initialize.argtypes = [W.HANDLE, C.POINTER(C.c_void_p)]
usb.WinUsb_QueryPipe.argtypes = [C.c_void_p, C.c_ubyte, C.c_ubyte, C.c_void_p]
usb.WinUsb_SetPipePolicy.argtypes = [C.c_void_p, C.c_ubyte, W.ULONG, W.ULONG, C.c_void_p]
usb.WinUsb_ResetPipe.argtypes = [C.c_void_p, C.c_ubyte]
usb.WinUsb_FlushPipe.argtypes = [C.c_void_p, C.c_ubyte]
for fn in (usb.WinUsb_ReadPipe, usb.WinUsb_WritePipe):
    fn.argtypes = [C.c_void_p, C.c_ubyte, C.c_void_p, W.ULONG, C.POINTER(W.ULONG), C.c_void_p]


class PipeInfo(C.Structure):
    _fields_ = [("type", C.c_int), ("id", C.c_ubyte), ("maxpacket", C.c_ushort), ("interval", C.c_ubyte)]


def device_paths():
    base = r"SYSTEM\CurrentControlSet\Enum\USB\VID_2207&PID_310D"
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, base) as k:
        for i in range(winreg.QueryInfoKey(k)[0]):
            inst = winreg.EnumKey(k, i)
            try:
                with winreg.OpenKey(k, inst + r"\Device Parameters") as p:
                    guid = winreg.QueryValueEx(p, "DeviceInterfaceGUIDs")[0][0]
            except OSError:
                continue
            yield r"\\?\usb#vid_2207&pid_310d#%s#%s" % (inst.lower(), guid.lower())


class Frame:
    def __init__(self):
        for path in device_paths():
            h = k32.CreateFileW(path, 0xC0000000, 3, None, 3, 0x40000000, None)
            if h not in (None, W.HANDLE(-1).value):
                break
        else:
            sys.exit("Frame not found in USB recovery mode (error %d)." % C.get_last_error())
        self.h = C.c_void_p()
        if not usb.WinUsb_Initialize(h, C.byref(self.h)):
            sys.exit("WinUSB open failed, error %d" % C.get_last_error())
        self.epin = self.epout = None
        for i in range(8):
            p = PipeInfo()
            if not usb.WinUsb_QueryPipe(self.h, 0, i, C.byref(p)):
                break
            if p.type == 2:  # bulk
                if p.id & 0x80:
                    self.epin = p.id
                else:
                    self.epout = p.id
        if self.epin is None or self.epout is None:
            sys.exit("Bulk endpoints not found.")
        ms = W.ULONG(3000)
        for ep in (self.epin, self.epout):
            usb.WinUsb_SetPipePolicy(self.h, ep, 3, 4, C.byref(ms))  # PIPE_TRANSFER_TIMEOUT
        self.tag = int(time.time()) & 0xFFFFFF

    def clear(self):
        for ep in (self.epin, self.epout):
            usb.WinUsb_FlushPipe(self.h, ep) if ep & 0x80 else None
            if not usb.WinUsb_ResetPipe(self.h, ep):
                print("reset pipe %02x: error %d" % (ep, C.get_last_error()))

    def _recv(self, n):
        out = b""
        while len(out) < n:
            buf = C.create_string_buffer(n - len(out))
            got = W.ULONG()
            if not usb.WinUsb_ReadPipe(self.h, self.epin, buf, n - len(out), C.byref(got), None):
                raise IOError("read failed, error %d" % C.get_last_error())
            if not got.value:
                raise IOError("empty read")
            out += buf.raw[: got.value]
        return out

    def command(self, op, reply=0, addr=0, count=0, cdb=6):
        if op not in ALLOWED:
            raise ValueError("opcode %#x is not allowed" % op)
        self.tag += 1
        flag = 0x00 if op == RESTART else 0x80
        req = struct.pack("<4sIIBBB", b"USBC", self.tag, reply, flag, 0, cdb)
        req += struct.pack(">BBIBH7x", op, 0, addr, 0, count)
        assert len(req) == 31
        got = W.ULONG()
        if not usb.WinUsb_WritePipe(self.h, self.epout, req, len(req), C.byref(got), None):
            raise IOError("send failed, error %d" % C.get_last_error())
        data = self._recv(reply) if reply else b""
        sig, tag, _, status = struct.unpack("<4sIIB", self._recv(13))
        if sig != b"USBS" or tag != self.tag:
            raise IOError("bad reply")
        return data, status

    def read(self, sector, count):
        out = b""
        while count:
            n = min(count, CHUNK)
            data, status = self.command(READ_LBA, n * SECTOR, sector, n, 10)
            if status:
                raise IOError("frame reported status %d at sector %#x" % (status, sector))
            out += data
            sector += n
            count -= n
        return out


# name: physical start sector on the eMMC
START = {"00-loader-first8MB": 0, "01-uboot": 0x4000, "02-misc": 0x6000, "03-resource": 0x8000,
         "04-kernel": 0x10000, "05-boot": 0x16000, "06-recovery": 0x1C000, "07-backup": 0x2C000,
         "08-cache": 0x4C000, "09-metadata": 0x8C000, "10-kpanic": 0x94000, "11-system": 0x96000,
         "12-radical_update": 0x296000}


def saved(name):
    return os.path.join(BACKUP, name + ".img")


def sample(name, offset, count):
    with open(saved(name), "rb") as f:
        f.seek(offset * SECTOR)
        return f.read(count * SECTOR)


def find_shift(fr):
    """Recovery mode may number sectors from the partition table (physical 0x2000)."""
    want = sample("05-boot", 0, 8)
    for shift in (0, 0x2000):
        got = fr.read(START["05-boot"] - shift, 8)
        print("  boot header with shift %#x: %s" % (shift, "MATCH" if got == want else got[:8]))
        if got == want:
            return shift
    sys.exit("Neither numbering matched the backup.")


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else "ready"
    fr = Frame()
    try:
        fr.command(READY)
    except IOError as e:
        print("no answer (%s), clearing the USB pipes" % e)
        fr.clear()
        fr.command(READY)
    print("frame is ready, chip", fr.command(CHIP_INFO, 16)[0][:4][::-1].decode("ascii", "replace"))
    if what == "restart":
        print("restart status", fr.command(RESTART)[1])
    elif what == "check":
        shift = find_shift(fr)
        bad = 0
        for name, start in START.items():
            if start < shift:
                continue
            total = os.path.getsize(saved(name)) // SECTOR
            for label, off in (("start", 0), ("middle", total // 2), ("end", total - 64)):
                got = fr.read(start - shift + off, 64)
                ok = got == sample(name, off, 64)
                bad += not ok
                note = " (0xCC filler: read limit)" if got == b"\xcc" * len(got) else ""
                print("  %-18s %-6s %s%s" % (name, label, "match" if ok else "DIFFERENT", note))
        print("differences:", bad)
    elif what == "full":
        name = sys.argv[2]
        shift = find_shift(fr)
        total = os.path.getsize(saved(name)) // SECTOR
        t = time.time()
        got = hashlib.md5(fr.read(START[name] - shift, total)).hexdigest()
        with open(saved(name), "rb") as f:
            want = hashlib.md5(f.read()).hexdigest()
        print("%s: %s in %.1fs (%s)" % (name, "MATCH" if got == want else "DIFFERENT", time.time() - t, got))


if __name__ == "__main__":
    main()
