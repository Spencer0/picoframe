"""Builds the picture U-Boot shows at power-on: SpenceOS and a lightning bolt.

  python -I tools-src/mklogo.py          build/logo.img, build/logo-stock.img and build/logo.png
  python -I tools-src/mklogo.py turned   the same, for a frame that stands the other way up

U-Boot takes it from the `resource` partition, which also holds the hardware description
U-Boot needs. So these files are only the sectors of the two pictures (one for U-Boot, one it
hands to Linux), the same size as the maker's, and loop/logo.sh writes nothing else.
Prints what logo.sh needs: the checksums of what comes before, and of everything with ours in.
"""
import hashlib
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIRST, COUNT = 211, 308  # sectors of 512 bytes; also in loop/logo.sh
W, H = 800, 1280         # the panel is upright, the frame lies on its side
BACK = 0x0A0D1A
# U-Boot cannot tell which way up the frame is. On its stand it is the other way up from
# what the apps start with, so that is the usual picture.
TURNED = sys.argv[1:] != ["turned"]
WHITE, BOLT = 0xFFFFFF, 0xFFC83D
SHADES = 100
SHAPE = ((62, 0), (0, 92), (42, 92), (26, 160), (98, 58), (54, 58), (78, 0))  # the bolt, 160 high


def layer(draw):
    """Coverage 0 to 255 over the frame lying on its side, drawn large and shrunk for smooth edges."""
    im = Image.new("L", (H * 4, W * 4))
    draw(ImageDraw.Draw(im))
    return im.resize((H, W), Image.LANCZOS)


def pixels(turned):
    font = ImageFont.truetype(os.path.join(ROOT, "os", "assets", "Roboto-Medium.ttf"), 132 * 4)
    left, top, right, bottom = font.getbbox("SpenceOS")
    cap = font.getbbox("S")
    gap, scale = 40 * 4, 4
    x0 = (H * 4 - (98 * scale + gap + right - left)) // 2
    mid = W * 2
    bolt = layer(lambda d: d.polygon([(x0 + x * scale, mid + (y - 80) * scale) for x, y in SHAPE], fill=255))
    text = layer(lambda d: d.text((x0 + 98 * scale + gap - left, mid - (cap[1] + cap[3]) // 2), "SpenceOS", font=font, fill=255))
    out = bytearray(W * H)  # palette number 0 is the background
    for first, im in ((0, text), (SHADES, bolt)):
        # The panel's lines run up the frame, from its right edge: gfx_px in os/core/gfx.h.
        for i, v in enumerate(im.transpose(Image.ROTATE_270 if turned else Image.ROTATE_90).tobytes()):
            shade = round(v * SHADES / 255)
            if shade:
                out[i] = first + shade
    return bytes(out)


def palette():
    colors = [BACK]
    for c in (WHITE, BOLT):
        for s in range(1, SHADES + 1):
            colors.append(sum(round(((BACK >> b & 255) * (SHADES - s) + (c >> b & 255) * s) / SHADES) << b for b in (0, 8, 16)))
    return b"".join(struct.pack("<I", c) for c in colors + [0] * (256 - len(colors)))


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
    im = Image.frombytes("P", (W, H), px)
    im.putpalette([v for i in range(256) for v in reversed(pic[54 + 4 * i:57 + 4 * i])])
    im.convert("RGB").transpose(Image.ROTATE_270 if not TURNED else Image.ROTATE_90).save(os.path.join(ROOT, "build", "logo.png"))
    pic = bmp(pixels(not TURNED), stock[a[0] * 512:a[0] * 512 + a[1]])
    other = (pic + bytes(room - len(pic))) * 2  # ours the other way up may be there already
    md5 = [hashlib.md5(d).hexdigest() for d in (head, head + old, head + ours, head + other)]
    print("head %s stock %s ours %s other %s" % tuple(md5))


main()
