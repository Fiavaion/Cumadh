#!/usr/bin/env python3
"""Generate Cré's application icon (packaging/windows/cre.ico).

    python tools/gen_icon.py            # write packaging/windows/cre.ico
    python tools/gen_icon.py --check    # exit 1 if the committed icon's images differ

The icon is drawn procedurally by this script: a lump of clay (a shaded sphere with a
thumb-print dent) on a rounded slate square. It is Cré's own drawing, Apache-2.0 like the
rest of the repository; nothing is taken from any other program's artwork.

The .ico holds 16, 24, 32, 48, 64 and 256 pixel images, each a 32-bit RGBA PNG (Windows
Vista and later read PNG images inside .ico files at every size). Each size is drawn
directly with 4 x 4 supersampling rather than scaled down from the largest, so the small
sizes stay sharp. The icon is used for cre.exe (src/app/cre.rc), the Start-menu shortcut,
the .cre file type and Add/Remove Programs (packaging/windows/cre.wxs).

Standard library only (zlib, struct, math).
"""

import argparse
import math
import pathlib
import struct
import sys
import zlib

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
ICON_PATH = REPO_ROOT / "packaging" / "windows" / "cre.ico"
SIZES = [16, 24, 32, 48, 64, 256]
SUPERSAMPLE = 4

BACKGROUND = (0.17, 0.24, 0.29)  # slate
CLAY = (0.80, 0.47, 0.29)  # terracotta
LIGHT = (-0.45, -0.55, 0.70)  # towards the viewer, from the upper left


def _normalise(v):
    length = math.sqrt(sum(c * c for c in v))
    return tuple(c / length for c in v)


def _rounded_square(x, y, radius):
    """Coverage test for a square of side 1 centred on (0.5, 0.5) with rounded corners."""
    dx = max(abs(x - 0.5) - (0.5 - radius), 0.0)
    dy = max(abs(y - 0.5) - (0.5 - radius), 0.0)
    return dx * dx + dy * dy <= radius * radius


def sample(x, y):
    """Colour (r, g, b, a) in 0..1 at the point (x, y) of the unit square, y down."""
    if not _rounded_square(x, y, 0.18):
        return (0.0, 0.0, 0.0, 0.0)
    cx, cy, r = 0.5, 0.54, 0.34
    u, v = (x - cx) / r, (y - cy) / r
    d2 = u * u + v * v
    if d2 > 1.0:
        # A soft shadow under the clay.
        shadow = max(0.0, 1.0 - math.hypot(u * 0.9, (v - 0.35) * 1.6) / 1.25)
        k = 1.0 - 0.35 * shadow
        return (BACKGROUND[0] * k, BACKGROUND[1] * k, BACKGROUND[2] * k, 1.0)
    n = (u, v, math.sqrt(1.0 - d2))
    # The thumb print: a shallow dent above and right of centre tilts the normal inwards.
    tu, tv, tr = u - 0.28, v + 0.22, 0.42
    t2 = (tu * tu + tv * tv) / (tr * tr)
    if t2 < 1.0:
        depth = math.sin(math.pi * math.sqrt(t2))
        n = _normalise((n[0] - tu * depth * 0.9, n[1] - tv * depth * 0.9, n[2]))
    light = _normalise(LIGHT)
    lambert = max(0.0, sum(a * b for a, b in zip(n, light)))
    half = _normalise((light[0], light[1], light[2] + 1.0))
    specular = max(0.0, sum(a * b for a, b in zip(n, half))) ** 40
    shade = 0.28 + 0.78 * lambert
    return tuple(min(1.0, c * shade + 0.35 * specular) for c in CLAY) + (1.0,)


def render(size):
    """RGBA bytes, row by row, of the icon at `size` x `size` pixels."""
    pixels = bytearray()
    step = 1.0 / (size * SUPERSAMPLE)
    for py in range(size):
        for px in range(size):
            acc = [0.0, 0.0, 0.0, 0.0]
            for sy in range(SUPERSAMPLE):
                for sx in range(SUPERSAMPLE):
                    x = (px * SUPERSAMPLE + sx + 0.5) * step
                    y = (py * SUPERSAMPLE + sy + 0.5) * step
                    r, g, b, a = sample(x, y)
                    # Premultiplied while averaging, so edges do not darken.
                    acc[0] += r * a
                    acc[1] += g * a
                    acc[2] += b * a
                    acc[3] += a
            count = SUPERSAMPLE * SUPERSAMPLE
            alpha = acc[3] / count
            if alpha > 0.0:
                rgb = [c / acc[3] for c in acc[:3]]
            else:
                rgb = [0.0, 0.0, 0.0]
            pixels += bytes(round(255 * c) for c in rgb) + bytes([round(255 * alpha)])
    return bytes(pixels)


def _chunk(tag, payload):
    body = tag + payload
    return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)


def encode_png(size, rgba):
    rows = b"".join(b"\x00" + rgba[y * size * 4:(y + 1) * size * 4] for y in range(size))
    header = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)  # 8-bit RGBA
    return (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", header) + _chunk(b"IDAT", zlib.compress(rows, 9))
            + _chunk(b"IEND", b""))


def encode_ico(images):
    """`images`: [(size, png bytes)]. The ICONDIR, one ICONDIRENTRY per image, the PNGs."""
    out = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    for size, png in images:
        side = 0 if size >= 256 else size  # 0 means 256
        out += struct.pack("<BBBBHHII", side, side, 0, 0, 1, 32, len(png), offset)
        offset += len(png)
    for _, png in images:
        out += png
    return out


def decode_ico_pixels(data):
    """{size: RGBA bytes} of an .ico this script wrote (PNG images, filter type 0)."""
    _, _, count = struct.unpack_from("<HHH", data, 0)
    result = {}
    for i in range(count):
        side, _, _, _, _, _, length, offset = struct.unpack_from("<BBBBHHII", data, 6 + 16 * i)
        size = side or 256
        png = data[offset:offset + length]
        idat = b""
        pos = 8
        while pos < len(png):
            (n,) = struct.unpack_from(">I", png, pos)
            tag = png[pos + 4:pos + 8]
            if tag == b"IDAT":
                idat += png[pos + 8:pos + 8 + n]
            pos += 12 + n
        raw = zlib.decompress(idat)
        stride = size * 4 + 1
        result[size] = b"".join(raw[y * stride + 1:(y + 1) * stride] for y in range(size))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="compare with the committed icon")
    args = parser.parse_args()

    rendered = {size: render(size) for size in SIZES}
    if args.check:
        if not ICON_PATH.exists() or decode_ico_pixels(ICON_PATH.read_bytes()) != rendered:
            print(f"{ICON_PATH.relative_to(REPO_ROOT)} differs; run tools/gen_icon.py")
            return 1
        print("icon up to date")
        return 0
    ICON_PATH.parent.mkdir(parents=True, exist_ok=True)
    ICON_PATH.write_bytes(encode_ico([(size, encode_png(size, rendered[size])) for size in SIZES]))
    print(f"wrote {ICON_PATH.relative_to(REPO_ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
