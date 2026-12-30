"""Builds our own kernel, and tests it on this PC.

  python -I tools-src/mkkernel.py          build/kernel.img, an image for the main slot
  python -I tools-src/mkkernel.py try      send it to our running kernel, which starts it
                                           from memory: nothing is written to the frame
  python -I tools-src/mkkernel.py public   build/kernel.bin, a kernel for the frame to fetch itself.
                                           Needs only clang, lld and llvm: GitHub builds it so
  python -I tools-src/mkkernel.py test     run it in the Android SDK's emulator, against
                                           os/kernel/model.c, which plays the frame's chips
  python -I tools-src/mkkernel.py test 10 11    only these; the numbers are in os/kernel/hw.h
  python -I tools-src/mkkernel.py shot     the frame's screen, to build/shot.png
  python -I tools-src/mkkernel.py log      what our kernel has noted since it started
  python -I tools-src/mkkernel.py touch X Y    press the screen there (1280 x 800)
Pictures and logs of tests go to a folder for each test in build/kernel/.
"""
import datetime
import glob
import gzip
import hashlib
import os
import struct
import shutil
import subprocess
import sys
import time
import zlib
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mkboot  # noqa: E402

ROOT = os.path.dirname(HERE)
SDK = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk")
BIN = os.path.join(SDK, "ndk", "26.3.11579264", "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin")
OUT = os.path.join(ROOT, "build", "kernel")
TRY = os.path.join(OUT, "try.bin")
LOW = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
MAIN_SLOT = 12 * 1024 * 1024
PUBLIC = sys.argv[1:2] == ["public"]


def tool(name):
    """From the Android tools, or for a public build whatever clang this machine has."""
    return shutil.which(name) or sys.exit("%s is needed: apt-get install clang lld llvm" % name) if PUBLIC else os.path.join(BIN, name + ".exe")


def version():
    """The number of commits. Settings offers a system with a higher one than the one that runs."""
    r = subprocess.run(["git", "rev-list", "--count", "HEAD"], cwd=ROOT, capture_output=True, text=True)
    return int(r.stdout) if r.returncode == 0 else 0


def compile_kernel(name, *flags, at):
    if not PUBLIC and not os.path.exists(os.path.join(ROOT, "build", "touch_fw.bin")):
        subprocess.run([sys.executable, "-I", os.path.join(HERE, "touchfw.py")], check=True)
    if not PUBLIC and not os.path.exists(os.path.join(ROOT, "build", "wifi_fw.bin")):
        subprocess.run([sys.executable, "-I", os.path.join(HERE, "wififw.py")], check=True)
    src = [p for d, e in (("kernel", "S"), ("kernel", "c"), ("core", "c"), ("core", "S")) for p in glob.glob("os/%s/*.%s" % (d, e), root_dir=ROOT)]
    out = os.path.join(OUT, name)
    subprocess.run([tool("clang"), "--target=armv7a-none-eabihf", "-mcpu=cortex-a7", "-mfpu=neon-vfpv4",
                    "-mfloat-abi=hard", "-marm", "-O3", "-g", "-Wall", "-Wextra", "-ffreestanding", "-mno-unaligned-access",
                    "-fno-builtin-memcpy", "-fno-builtin-memset", "-DVERSION=%d" % version(), *flags, *os.environ.get("KERNEL_FLAGS", "").split(), "-Ios/core", "-nostdlib", "-fuse-ld=lld",
                    "-Wl,-T,os/kernel/kernel.ld", "-Wl,--defsym=LINK_AT=%#x" % at, "-Wl,--no-warn-mismatch", "-o", out, *src],
                   cwd=ROOT, check=True, creationflags=LOW)
    return out


def flat(name, *flags):
    elf = compile_kernel(name + ".elf", *flags, at=0x70000000)
    raw = os.path.join(OUT, name + ".bin")
    subprocess.run([tool("llvm-objcopy"), "-O", "binary", elf, raw], check=True)
    with open(raw, "rb") as f:
        k = bytearray(f.read())
    if k[0x24:0x28] != bytes.fromhex("18286f01") or k[0x30:0x34] != b"FROS" or len(k) != struct.unpack("<I", k[0x2C:0x30])[0]:
        sys.exit("The kernel's header is not where it should be.")
    return k + bytes(-len(k) % 4)


def public():
    """For the frame to fetch: without the makers' programs for its chips, which it adds itself."""
    k = flat("public", "-DPUBLIC")
    out = os.path.join(ROOT, "build", "kernel.bin")
    with open(out, "wb") as f:
        f.write(k + struct.pack("<I", zlib.crc32(k)))
    print("build/kernel.bin: %.2f MB, version %d" % (len(k) / 1e6, version()))


def image():
    k = flat("frame")
    # The frame has no clock chip. Allow for the time from here to the first picture.
    now = datetime.datetime.now() + datetime.timedelta(seconds=40)
    struct.pack_into("<I", k, 0x34, int(now.replace(tzinfo=datetime.timezone.utc).timestamp()))
    with open(TRY, "wb") as f:
        f.write(k + struct.pack("<I", zlib.crc32(k)))
    with open(mkboot.STOCK, "rb") as f:
        stock = f.read()
    _, _, second = mkboot.unpack(stock)
    # Our kernel ignores the ramdisk, but U-Boot expects one, and shows the logo from the third part.
    ramdisk = gzip.compress(mkboot.write_cpio({}), 9, mtime=0)
    img = mkboot.pack(stock, bytes(k), ramdisk, second)
    if mkboot.unpack(img) != [bytes(k), ramdisk, second] or len(img) > MAIN_SLOT:
        sys.exit("The image does not read back correctly.")
    out = os.path.join(ROOT, "build", "kernel.img")
    with open(out, "wb") as f:
        f.write(img)
    print("build/kernel.img: kernel %.2f MB (the maker's Linux is 6.8), md5 %s" % (len(k) / 1e6, hashlib.md5(img).hexdigest()))


ADB = os.path.join(SDK, "platform-tools", "adb.exe")


def ask(*what):
    r = subprocess.run([ADB, "-s", "picoframe", *what], stdin=subprocess.DEVNULL, capture_output=True, timeout=20)
    if r.returncode:
        sys.exit("Our kernel does not answer: " + r.stderr.decode("utf-8", "replace").strip())
    return r.stdout


def shot():
    from PIL import Image
    raw = ask("exec-out", "shot")
    out = os.path.join(ROOT, "build", "shot.png")
    Image.frombytes("RGB", (800, 1280), raw, "raw", "BGRX").transpose(Image.ROTATE_270).save(out)
    print(out)


def try_it(what=TRY):
    image()
    adb = ADB

    def ours():
        r = subprocess.run([adb, "devices"], stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=20)
        return "picoframe\tdevice" in r.stdout
    if not ours():
        sys.exit("Our kernel is not running. Start it with: loop\\fr.ps1 kernel")
    t = time.time()
    with open(TRY, "rb") as f:
        subprocess.run([adb, "-s", "picoframe", "exec-in", "run"], stdin=f, check=True, timeout=30)
    sent, gone = time.time() - t, False
    while time.time() - t < 20:
        up = ours()
        gone |= not up
        if up and gone:
            print("sent in %.1f s, running after %.1f s" % (sent, time.time() - t))
            return
        time.sleep(0.05)
    sys.exit("Sent in %.1f s, but it did not come back. If the screen is stuck it restarts by itself within half a minute." % sent)


def emulate(elf, where, seconds):
    """The Android emulator is QEMU inside. Given an empty phone, it will also be a plain ARM machine.

    Given a flat file it loads it like Linux, at 0x40010000. So the kernel has to move itself, as on the frame."""
    raw = os.path.join(where, os.path.basename(elf)[:-4] + ".bin")
    subprocess.run([os.path.join(BIN, "llvm-objcopy.exe"), "-O", "binary", elf, raw], check=True)
    emu, avd = os.path.join(SDK, "emulator"), os.path.join(where, "avd")
    os.makedirs(os.path.join(avd, "fos.avd"), exist_ok=True)
    with open(os.path.join(avd, "fos.ini"), "w") as f:
        f.write("path=%s\ntarget=android-25\n" % os.path.join(avd, "fos.avd"))
    with open(os.path.join(avd, "fos.avd", "config.ini"), "w") as f:
        f.write("\n".join("""abi.type=arm64-v8a
hw.cpu.arch=arm64
hw.cpu.ncore=1
hw.ramSize=1024
hw.lcd.width=480
hw.lcd.height=800
hw.gpu.enabled=no
hw.audioInput=no
hw.audioOutput=no
disk.dataPartition.size=64M
image.sysdir.1=system-images/android-25/google_apis/arm64-v8a/""".split("\n")) + "\n")
    env = dict(os.environ, ANDROID_SDK_ROOT=SDK, ANDROID_AVD_HOME=avd)
    env["PATH"] = os.pathsep.join([os.path.join(emu, "lib64"), os.path.join(emu, "lib64", "qt", "lib"), os.path.join(emu, "lib"), env["PATH"]])
    args = [os.path.join(emu, "qemu", "windows-x86_64", "qemu-system-armel-headless.exe"), "-avd", "fos", "-no-window", "-no-audio",
            "-no-snapshot", "-no-boot-anim", "-no-metrics", "-gpu", "off", "-accel", "off", "-qemu", "-M", "virt", "-cpu", "cortex-a15",
            "-smp", "1", "-m", "1024", "-kernel", os.path.basename(raw), "-semihosting", "-serial", "null"]
    log = os.path.join(where, "kernel.log")
    open(log, "w").close()
    with open(os.path.join(where, "emulator.log"), "wb") as f:
        try:
            subprocess.run(args, cwd=where, env=env, stdout=f, stderr=f, timeout=seconds, creationflags=LOW)
        except subprocess.TimeoutExpired:
            return "It never finished.\n"
    with open(log, "rb") as f:
        return f.read().rstrip(b"\0").decode("ascii", "replace")


def pictures(where):
    from PIL import Image  # optional: only to look at the result
    raws = sorted(glob.glob(os.path.join(where, "kernel_*.raw")))
    sheet = Image.new("RGB", (640 * 3, 400 * ((len(raws) + 2) // 3)))
    for i, p in enumerate(raws):
        with open(p, "rb") as f:
            im = Image.frombytes("RGB", (800, 1280), f.read(), "raw", "BGRX").transpose(Image.ROTATE_270)
        sheet.paste(im.resize((640, 400)), (i % 3 * 640, i // 3 * 400))
    sheet.save(os.path.join(OUT, "pictures.png"))


def saved(where):
    """The newest good save on the emulated chip, read without any of the kernel's code."""
    if not os.path.exists(os.path.join(where, "disk.raw")):
        return 0, {}, b""
    with open(os.path.join(where, "disk.raw"), "rb") as f:
        disk = f.read()
    best = (0, {})
    for p in range(64):
        d = disk[p * 16384:(p + 1) * 16384]
        magic, seq, n, crc = struct.unpack("<8sIII", d[:20])
        if magic != b"FROSSAVE" or n > 16364 or zlib.crc32(d[20:20 + n]) != crc or seq <= best[0]:
            continue
        items, at = {}, 20
        while at < 20 + n:
            size = struct.unpack("<i", d[at + 16:at + 20])[0]
            items[d[at:at + 16].rstrip(b"\0").decode()] = d[at + 20:at + 20 + size]
            at += 20 + (size + 3) // 4 * 4
        best = (seq, items)
    log = disk[2048 * 512:]
    return best + (log[512:512 + struct.unpack("<I", log[8:12])[0]] if log[:8] == b"FROSLOG!" else b"",)


def test():
    left, ready = "MODEL: restart into Linux", "storage: ready"
    full = ["arithmetic: 0 wrong", "touch check 0000005a", "id 00000013: ok, try ", "screen turned upside down", "screen turned upright", "asked to stop",
            "processor clock raised, supply 1252 mV", ready, "storage: saved copy", left]
    # Runs in one group follow each other on the same storage chip, as after switching off and on.
    groups = [
        [("the power goes during a save", 7, ["storage: saved copy 2", "MODEL: the power went"]),
         ("starting after that", 0, full + ["is damaged, trying the one before", "saves from copy 2"])],
        [("a full session", 0, full), ("the same after a power cycle", 0, full + ["saves from copy"])],
        [("no touch chip", 1, ["touch start failed", "no touch, going back", left])],
        [("touch chip stops", 2, ["touch chip stopped, starting it again", "asked to stop", left])],
        [("a crash", 3, ["If it fails, Linux starts", "FAULT bad memory access", "data 00000040", left])],
        [("no storage chip", 5, ["storage: the startup slots are not where", "asked to stop", left])],
        [("other data in our storage area", 6, ["storage: something else is in our area", "asked to stop", left])],
        [("a test run the PC asked for", 8, ["test run: going back after 5 s", "test run over", "speed left alone", "bus: 2 answered", " 0 different", left])],
        [("a PC on the USB cable", 9, ["usb: plugged in, high speed", "usb: adb connected", "down 200,350", "got the bridge's key",
                                      "bridge connected", "the PC asked, going back to our kernel", "MODEL: restart into our kernel",
                                      "done with the kernel it sent"])],
        [("a wrong password", 12, ["wifi: Wrong password", "asked to stop", left])],
        [("Wi-Fi", 10, ["wifi: connected", "net: address 10.0.0.77, router 10.0.0.1", "MODEL: our router told where it is", "new key for the group", "MODEL: our router got its answer",
                         "sent away, reason 7", "no longer hears us", "wifi: running after", "version 9_9_9 model", "wifi: 3 networks nearby", "-055 ch  1  locked  alone",
                         "-055 ch  6  locked  first", "-055 ch 11  locked  second", "asked to stop", left])],
        [("keeping a fetched system", 13, ["If it fails, the system in the slot starts", "came from the internet", "this system is kept in place 0", left]),
         ("starting it after a power cycle", 13, ["If it fails, the system in the slot starts", "came from the storage", "this system is kept in place 0", left]),
         ("the kept one is damaged", 13, ["came from the internet", "this system is kept in place 1", left]),
         ("the kept one never lasts", 13, ["came from the internet", "this system is kept in place 0", left])],
        [("no Wi-Fi chip", 11, ["wifi: no chip answers", "wifi: given up", "asked to stop", left])],
    ]
    only = {int(n) for n in sys.argv[2:]}
    groups = [g for g in groups if not only or only & {n for _, n, _ in g}]
    kinds = sorted({n for g in groups for _, n, _ in g})
    at_once = max(2, min(8, (os.cpu_count() or 4) // 2))
    with ThreadPoolExecutor(at_once) as pool:
        elfs = dict(zip(kinds, pool.map(lambda n: compile_kernel("test%d.elf" % n, "-DVIRT", "-DTEST=%d" % n, at=0x50000000), kinds)))

    def run(group):
        lines, bad, before = [], 0, None
        where = os.path.join(OUT, "test%d" % group[0][1])
        shutil.rmtree(where, ignore_errors=True)  # only this script writes there
        os.makedirs(where)
        for i, (what, n, want) in enumerate(group):
            if n == 13 and i >= 2:  # what went wrong with the one that is kept
                with open(os.path.join(where, "disk.raw"), "r+b") as f:
                    f.seek(4096 * 512 + (100 * 512 if i == 2 else (16384 + 1) * 512))
                    f.write(b"spoiled" if i == 2 else b"FROS\3\0\0\0")
            log = emulate(elfs[n], where, 90)
            with open(os.path.join(where, "log%d.txt" % (i + 1)), "w") as f:
                f.write(log)
            missing = [w for w in want if w not in log]
            missing += [s for s in log.split("\n") if "MODEL line" in s or ("FAULT" in s and n != 3)][:1]
            if "came from " + ("6000" if n in (9, 13) else "4001") not in log:
                missing.append("moving itself into place")
            seq, items, kept = saved(where)
            if n == 0:
                if items.get("2048", b"")[:4] != b"8402" or len(items.get("time", b"")) not in (4, 8):
                    missing.append("the game and the time on the chip, found %s" % list(items))
                if b"asked to stop" not in kept:
                    missing.append("the log on the chip")
                if before and (seq <= before[0] or items["time"][:4] <= before[1]["time"][:4]):
                    missing.append("newer saves than the run before")
                answers = [int(s.split("answered in ")[1].split()[0]) for s in log.split("\n") if "answered in" in s]
                if len(answers) < 10:
                    missing.append("answers to touches: only %d" % len(answers))
                else:
                    lines.append("     answered %d touches in %.1f to %.1f ms (emulated speed)" % (len(answers), min(answers) / 1e3, max(answers) / 1e3))
                pictures(where)
            if n in (10, 12):
                with open(os.path.join(where, "disk.raw"), "rb") as f:
                    if b" password" in f.read().replace(b"Wrong password", b"") or " password" in log.replace("Wrong password", ""):
                        missing.append("keeping the password to itself")
                if (len(items.get("network", b"")) == 72) != (n == 10):
                    missing.append("the network on the chip, found %s" % list(items))
                if n == 10 and log.count("wifi: connected") < 2:
                    missing.append("connecting twice")
            if n == 9 and "clock moved" in log:
                missing.append("handing the time to the new kernel")
            if n == 13:
                with open(os.path.join(where, "disk.raw"), "rb") as f:
                    d = f.read()[4096 * 512:]
                facts = [struct.unpack("<8s5I", d[p:p + 28]) + struct.unpack("<8sI", d[p + 512:p + 524])[1:] for p in (0, 16384 * 512)]
                want_seq = [(1, 0), (1, 0), (1, 2), (3, 2)][i]
                if tuple(f[1] if f[0] == b"FROSKEEP" else 0 for f in facts) != want_seq:
                    missing.append("the right systems on the chip, found %s" % facts)
                p = (0, 0, 1, 0)[i] * 16384 * 512
                if zlib.crc32(d[p + 4096:p + 4096 + facts[p > 0][2]]) != facts[p > 0][3] or any(d[p + 512:p + 1024]):
                    missing.append("a whole system on the chip")
            if n == 6 and seq:
                missing.append("leaving other data alone")
            before = seq, items
            bad += bool(missing)
            lines.append("%s %s%s" % ("FAIL" if missing else "ok  ", what, ": " + "; ".join(missing) if missing else ""))
        return bad, lines

    failed = 0
    with ThreadPoolExecutor(at_once) as pool:
        for bad, lines in pool.map(run, groups):
            failed += bad
            print("\n".join(lines), flush=True)
    sys.exit(bool(failed))


os.makedirs(OUT, exist_ok=True)
what = sys.argv[1] if sys.argv[1:] else ""
if what == "log":
    print(ask("shell", "log").decode("ascii", "replace"))
elif what == "touch" and len(sys.argv) == 4:
    print(ask("shell", "touch %d %d" % (int(sys.argv[2]), int(sys.argv[3]))).decode().strip())
elif what in ("", "test", "try", "shot", "public"):
    {"": image, "public": public, "test": test, "try": try_it, "shot": shot}[what]()
else:
    sys.exit(__doc__)
