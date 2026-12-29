"""Builds the picture U-Boot shows at power-on: a small picture frame with a face, and its name.

  python -I tools-src/mklogo.py          build/logo.img, build/logo-stock.img and build/logo.png
  python -I tools-src/mklogo.py turned   the same, for a frame that stands the other way up

U-Boot takes it from the `resource` partition, which also holds the hardware description
U-Boot needs. So these files are only the sectors of the two pictures (one for U-Boot, one it
hands to Linux), the same size as the maker's, and loop/logo.sh writes nothing else.
Prints what logo.sh needs: the checksums of what comes before, and of everything with ours in.
"""
import hashlib
import math
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIRST, COUNT = 211, 308  # sectors of 512 bytes; also in loop/logo.sh
W, H = 800, 1280         # the panel is upright, the frame lies on its side
# U-Boot cannot tell which way up the frame is. On its stand it is the other way up from
# what the apps start with, so that is the usual picture.
TURNED = sys.argv[1:] != ["turned"]
BACK, INK, WOOD, WOOD_DARK, SKY, HILL, HILL_2, SUN, BLUSH = (
    "#ffeee6", "#5a4150", "#ff9f8f", "#ee8577", "#cdeeff", "#a9e2b8", "#8fd3a6", "#ffd76b", "#ff8fa6")


def art():
    """A small picture frame with a face, over its name. Drawn at four times the size."""
    k = 4
    im = Image.new("RGB", (H * k, W * k), BACK)
    d = ImageDraw.Draw(im)
    cx, top = H * k // 2, 150 * k

    def box(x, y, w, h, r, fill, on=d):
        on.rounded_rectangle((cx + x * k, top + y * k, cx + (x + w) * k, top + (y + h) * k), r * k, fill=fill)

    def dot(x, y, rx, ry, fill, on=d):
        on.ellipse((cx + (x - rx) * k, top + (y - ry) * k, cx + (x + rx) * k, top + (y + ry) * k), fill=fill)

    def heart(x, y, r, fill):
        dot(x - r * 0.52, y, r * 0.6, r * 0.6, fill)
        dot(x + r * 0.52, y, r * 0.6, r * 0.6, fill)
        d.polygon([(cx + (x + i * r) * k, top + (y + j * r) * k) for i, j in ((-1.04, 0.28), (0, 1.35), (1.04, 0.28), (0, -0.2))], fill=fill)

    for x in (-92, 60):  # feet
        box(x, 236, 32, 40, 16, WOOD_DARK)
    box(-180, 4, 360, 254, 58, WOOD_DARK)
    box(-180, -4, 360, 252, 58, WOOD)
    # The photo inside: sky, sun and hills, cut to a rounded shape.
    photo, mask = im.copy(), Image.new("L", im.size, 0)
    box(-146, 28, 292, 188, 34, 255, ImageDraw.Draw(mask))
    pd = ImageDraw.Draw(photo)
    box(-150, 20, 300, 200, 0, SKY, pd)
    dot(104, 62, 21, 21, SUN, pd)
    dot(-84, 262, 150, 92, HILL, pd)
    dot(90, 268, 150, 84, HILL_2, pd)
    im.paste(photo, mask=mask)
    for x in (-56, 56):  # eyes with a glint, and cheeks
        dot(x, 112, 14, 18, INK)
        dot(x + 5, 105, 5, 6, "#ffffff")
        dot(x * 1.62, 142, 17, 10, BLUSH)
    d.arc((cx - 22 * k, top + 112 * k, cx + 22 * k, top + 150 * k), 15, 165, fill=INK, width=7 * k)
    for a in (15, 165):  # round ends for the smile
        x, y = 18.5 * math.cos(math.radians(a)), 131 + 15.5 * math.sin(math.radians(a))
        dot(x, y, 3.5, 3.5, INK)
    heart(224, 22, 20, BLUSH)
    heart(262, -18, 12, "#ffb3c1")
    heart(-226, 6, 14, "#ffb3c1")

    # Thin letters with a thick round pen give round ends. The pen needs extra room between them.
    font, pen, room = ImageFont.truetype(os.path.join(ROOT, "os", "assets", "Roboto-Light.ttf"), 120 * k), 7 * k, 11 * k
    name = "picoframe"
    x = cx - (font.getlength(name) + room * (len(name) - 1)) / 2
    for c in name:
        d.text((x, 570 * k), c, font=font, fill=INK, anchor="ls", stroke_width=pen, stroke_fill=INK)
        x += font.getlength(c) + room
    return im.resize((H, W), Image.LANCZOS).quantize(255, dither=Image.Dither.NONE)


def pixels(turned):
    # The panel's lines run up the frame, from its right edge: gfx_px in os/core/gfx.h.
    return ART.transpose(Image.ROTATE_270 if turned else Image.ROTATE_90).tobytes()


def palette():
    c = (ART.getpalette() + [0] * 768)[:768]
    return b"".join(bytes((c[i + 2], c[i + 1], c[i], 0)) for i in range(0, 768, 3))


def bmp(px, stock):
    """The maker's header, and only what the maker's picture uses: runs, ends of lines, one end."""
    out = bytearray(stock[:54] + palette())
    for y in reversed(range(H)):
        row, x = px[y * W:y * W + W], 0
        while x < W:
            n = 1
            while n < 254 and x + n < W and row[x + n] == row[x]:
                n += 1
            out += bytes((n, row[x]))
            x += n
        out += b"\0\0" if y else b"\0\1"
    if len(out) > len(stock):
        sys.exit("The picture is too detailed for its space.")
    return bytes(out) + bytes(len(stock) - len(out))


def decode(d):
    """Follows U-Boot's own steps (0x6001abf4 in the backup)."""
    px, x, y, p = bytearray(W * H), 0, H - 1, struct.unpack("<I", d[10:14])[0]
    while True:
        n, v = d[p], d[p + 1]
        p += 2
        if n:
            if x + n > W:
                sys.exit("A line of the picture is too long.")
            px[y * W + x:y * W + x + n] = bytes([v]) * n
            x += n
        elif v < 2:
            if x != W:
                sys.exit("A line of the picture is too short.")
            if v == 1:
                return bytes(px), y
            x, y = 0, y - 1
        else:
            sys.exit("Unexpected code in the picture.")


def main():
    with open(os.path.join(ROOT, "firmware-backup", "03-resource.img"), "rb") as f:
        stock = f.read()
    entries = {}
    for i in range(struct.unpack("<I", stock[12:16])[0]):
        e = stock[512 * (i + 1):512 * (i + 2)]
        entries[e[4:260].split(b"\0")[0]] = struct.unpack("<II", e[260:268])
    a, b = entries[b"logo.bmp"], entries[b"logo_kernel.bmp"]
    room = COUNT // 2 * 512
    if stock[:4] != b"RSCE" or a[0] != FIRST or b[0] != FIRST + COUNT // 2 or a[1] != b[1] or not room - 512 < a[1] <= room:
        sys.exit("The backup's pictures are not where they should be.")
    px = pixels(TURNED)
    pic = bmp(px, stock[a[0] * 512:a[0] * 512 + a[1]])
    if decode(pic) != (px, 0) or len(pic) != a[1]:
        sys.exit("The picture does not read back correctly.")
    ours = (pic + bytes(room - len(pic))) * 2
    head, end = stock[:FIRST * 512], (FIRST + COUNT) * 512
    old = stock[FIRST * 512:end]
    if len(ours) != len(old):
        sys.exit("Wrong size.")
    for name, data in (("logo.img", ours), ("logo-stock.img", old)):
        with open(os.path.join(ROOT, "build", name), "wb") as f:
            f.write(data)
    print("picture uses %d of %d bytes" % (len(pic.rstrip(b"\0")), a[1]))
    im = Image.frombytes("P", (W, H), px)
    im.putpalette([v for i in range(256) for v in reversed(pic[54 + 4 * i:57 + 4 * i])])
    im.convert("RGB").transpose(Image.ROTATE_270 if not TURNED else Image.ROTATE_90).save(os.path.join(ROOT, "build", "logo.png"))
    md5 = [hashlib.md5(d).hexdigest() for d in (head, head + old, head + ours)]
    print("head %s stock %s ours %s" % tuple(md5))


ART = art()
main()
