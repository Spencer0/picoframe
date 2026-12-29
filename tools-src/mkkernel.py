"""Builds our own kernel, and tests it on this PC.

  python -I tools-src/mkkernel.py          build/kernel.img, an image for the recovery slot
  python -I tools-src/mkkernel.py test     run it in the Android SDK's emulator, against
                                           os/kernel/model.c, which plays the frame's chips
Pictures and logs of the test go to build/kernel/.
"""
import datetime
import glob
import hashlib
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mkboot  # noqa: E402

ROOT = os.path.dirname(HERE)
SDK = os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
BIN = os.path.join(SDK, "ndk", "26.3.11579264", "toolchains", "llvm", "prebuilt", "windows-x86_64", "bin")
OUT = os.path.join(ROOT, "build", "kernel")
LOW = subprocess.BELOW_NORMAL_PRIORITY_CLASS


def compile_kernel(name, *flags, at):
    if not os.path.exists(os.path.join(ROOT, "build", "touch_fw.bin")):
        subprocess.run([sys.executable, "-I", os.path.join(HERE, "touchfw.py")], check=True)
    rt = glob.glob(os.path.join(BIN, "..", "lib", "clang", "*", "lib", "linux", "libclang_rt.builtins-arm-android.a"))[0]
    src = [p for d, e in (("kernel", "S"), ("kernel", "c"), ("core", "c"), ("core", "S")) for p in glob.glob("os/%s/*.%s" % (d, e), root_dir=ROOT)]
    out = os.path.join(OUT, name)
    subprocess.run([os.path.join(BIN, "clang.exe"), "--target=armv7a-none-eabihf", "-mcpu=cortex-a7", "-mfpu=neon-vfpv4",
                    "-mfloat-abi=hard", "-marm", "-O3", "-g", "-Wall", "-Wextra", "-ffreestanding", "-mno-unaligned-access",
                    "-fno-builtin-memcpy", "-fno-builtin-memset", *flags, "-Ios/core", "-nostdlib", "-fuse-ld=lld",
                    "-Wl,-T,os/kernel/kernel.ld", "-Wl,--defsym=LINK_AT=%#x" % at, "-Wl,--no-warn-mismatch", "-o", out, *src, rt],
                   cwd=ROOT, check=True, creationflags=LOW)
    return out


def image():
    elf = compile_kernel("frame.elf", at=0x70000000)
    raw = os.path.join(OUT, "frame.bin")
    subprocess.run([os.path.join(BIN, "llvm-objcopy.exe"), "-O", "binary", elf, raw], check=True)
    with open(raw, "rb") as f:
        k = bytearray(f.read())
    if k[0x24:0x28] != bytes.fromhex("18286f01") or k[0x30:0x34] != b"FROS" or len(k) != struct.unpack("<I", k[0x2C:0x30])[0]:
        sys.exit("The kernel's header is not where it should be.")
    # The frame has no clock chip. Allow for the time from here to the first picture.
    now = datetime.datetime.now() + datetime.timedelta(seconds=40)
    struct.pack_into("<I", k, 0x34, int(now.replace(tzinfo=datetime.timezone.utc).timestamp()))
    k += bytes(-len(k) % 4)
    with open(mkboot.STOCK, "rb") as f:
        stock = f.read()
    _, ramdisk, second = mkboot.unpack(stock)
    # Our kernel ignores the ramdisk, but U-Boot expects one, and shows the logo from the third part.
    img = mkboot.pack(stock, bytes(k), ramdisk, second)
    if mkboot.unpack(img) != [bytes(k), ramdisk, second] or len(img) > mkboot.SLOT:
        sys.exit("The image does not read back correctly.")
    out = os.path.join(ROOT, "build", "kernel.img")
    with open(out, "wb") as f:
        f.write(img)
    print("build/kernel.img: kernel %.2f MB (the maker's Linux is 6.8), md5 %s" % (len(k) / 1e6, hashlib.md5(img).hexdigest()))


def emulate(elf, seconds):
    """The Android emulator is QEMU inside. Given an empty phone, it will also be a plain ARM machine.

    Given a flat file it loads it like Linux, at 0x40010000. So the kernel has to move itself, as on the frame."""
    raw = elf[:-4] + ".bin"
    subprocess.run([os.path.join(BIN, "llvm-objcopy.exe"), "-O", "binary", elf, raw], check=True)
    emu, avd = os.path.join(SDK, "emulator"), os.path.join(OUT, "avd")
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
    log = os.path.join(OUT, "kernel.log")
    open(log, "w").close()
    with open(os.path.join(OUT, "emulator.log"), "wb") as f:
        try:
            subprocess.run(args, cwd=OUT, env=env, stdout=f, stderr=f, timeout=seconds, creationflags=LOW)
        except subprocess.TimeoutExpired:
            return "It never finished.\n"
    with open(log, "rb") as f:
        return f.read().rstrip(b"\0").decode("ascii", "replace")


def pictures():
    from PIL import Image  # optional: only to look at the result
    raws = sorted(glob.glob(os.path.join(OUT, "kernel_*.raw")))
    sheet = Image.new("RGB", (640 * 3, 400 * ((len(raws) + 2) // 3)))
    for i, p in enumerate(raws):
        with open(p, "rb") as f:
            im = Image.frombytes("RGB", (800, 1280), f.read(), "raw", "BGRX").transpose(Image.ROTATE_270)
        sheet.paste(im.resize((640, 400)), (i % 3 * 640, i // 3 * 400))
    sheet.save(os.path.join(OUT, "pictures.png"))


def test():
    left = "MODEL: restart into the working OS"
    cases = {
        0: ("a full session", ["touch check 0000005a", "motion sensor id 00000013: ok", "screen turned upside down", "screen turned upright",
                               "asked to stop", left]),
        1: ("no touch chip", ["touch start failed", "no touch, going back", left]),
        2: ("touch chip stops", ["touch chip stopped, starting it again", "asked to stop", left]),
        3: ("a crash", ["FAULT bad memory access", "data 00000040", left]),
    }
    failed = 0
    for n, (what, want) in cases.items():
        elf = compile_kernel("test%d.elf" % n, "-DVIRT", "-DTEST=%d" % n, at=0x50000000)
        log = emulate(elf, 90)
        with open(os.path.join(OUT, "test%d.log" % n), "w") as f:
            f.write(log)
        missing = [w for w in want if w not in log]
        if "MODEL line" in log or (n != 3 and "FAULT" in log):
            missing.append([s for s in log.split("\n") if "MODEL line" in s or "FAULT" in s][0])
        if "came from 4001" not in log:
            missing.append("moving itself into place")
        if n == 0:
            answers = [int(s.split("answered in ")[1].split()[0]) for s in log.split("\n") if "answered in" in s]
            if len(answers) < 10:
                missing.append("answers to touches: only %d" % len(answers))
            else:
                print("     answered %d touches in %.1f to %.1f ms (emulated speed)" % (len(answers), min(answers) / 1e3, max(answers) / 1e3))
            pictures()
        failed += bool(missing)
        print("%s %s%s" % ("FAIL" if missing else "ok  ", what, ": " + "; ".join(missing) if missing else ""), flush=True)
    sys.exit(bool(failed))


os.makedirs(OUT, exist_ok=True)
test() if sys.argv[1:] == ["test"] else image()
