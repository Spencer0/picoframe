"""Tests the apps on this PC, without the frame: the rules of the game, the browser, the network,
secure connections, asking Claude. Also draws every screen, to build/hostout/*.png to look at.

  python -I tools-src/pctest.py

Needs clang, and Pillow for the pictures (apt-get install clang lld python3-pil)."""
import glob
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = os.path.join(ROOT, "build", "hostout")
exe = os.path.join(ROOT, "build", "hosttest" + (".exe" if os.name == "nt" else ""))
cc = shutil.which("clang") or r"S:\LLVM\bin\clang.exe"
os.makedirs(out, exist_ok=True)
os.chdir(ROOT)
# web_test.c, hub_test.c, hue_test.c, weather_test.c, news_test.c and show_test.c each include the app they look into.
src = [p for p in glob.glob("os/core/*.c") if os.path.basename(p) not in ("web.c", "hub.c", "hue.c", "weather.c", "news.c", "show.c")]
src += ["os/core/font.S", "os/plat/host.c", "os/plat/web_test.c", "os/plat/hub_test.c", "os/plat/hue_test.c", "os/plat/weather_test.c", "os/plat/news_test.c", "os/plat/show_test.c"]
subprocess.run([cc, "-O1", "-Wall", "-Wextra", "-D_CRT_SECURE_NO_WARNINGS", "-Ios/core", "-fsanitize=undefined",
                "-fsanitize-trap=undefined", *src, "-o", exe] + ([] if os.name == "nt" else ["-lm"]), check=True)
failed = subprocess.run([exe, "."], cwd=out).returncode
try:
    from PIL import Image
    for p in glob.glob(os.path.join(out, "*.ppm")):
        Image.open(p).save(p[:-3] + "png")
except ImportError:
    print("No Pillow, so the pictures stay .ppm")
sys.exit(failed)
