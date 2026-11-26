#!/usr/bin/env python3
"""Generate Cumadh's application icon for every platform's package.

    python tools/gen_icon.py            # write the three icon files below
    python tools/gen_icon.py --check    # exit 1 if a committed icon's images differ

The icon is drawn procedurally by this script: a lump of clay (a shaded sphere with a
thumb-print dent) on a rounded slate square. It is Cumadh's own drawing, Apache-2.0 like the
rest of the repository; nothing is taken from any other program's artwork.

Each size is drawn directly with 4 x 4 supersampling (2 x 2 at 1024 pixels, already finer
than any screen shows it) rather than scaled down from the largest, so the small sizes stay
sharp. Every image is a 32-bit RGBA PNG.

- packaging/windows/cumadh.ico: 16, 24, 32, 48, 64 and 256 pixels (Windows Vista and later read
  PNG images inside .ico files at every size), for cumadh.exe (src/app/cumadh.rc), the Start-menu
  shortcut, the .cumadh file type and Add/Remove Programs (packaging/windows/cumadh.wxs).
- packaging/macos/cumadh.icns: 16 to 1024 pixels under the PNG icon types macOS 10.7 and later
  read (ICNS_TYPES), for Cumadh.app and the .cumadh document type (packaging/macos/Info.plist.in).
- packaging/linux/cumadh.png: 256 pixels, the hicolor theme icon of cumadh.desktop and the AppImage
  (packaging/linux).

Standard library only (zlib, struct, math).
"""

import argparse
import math
import pathlib
import struct
import sys
import zlib

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
ICO_PATH = REPO_ROOT / "packaging" / "windows" / "cumadh.ico"
ICO_SIZES = [16, 24, 32, 48, 64, 256]
ICNS_PATH = REPO_ROOT / "packaging" / "macos" / "cumadh.icns"
# ICNS element types holding PNG data, each with its pixel size. The "@2x" types (ic11 to ic14,
# ic10) are the Retina images of the point size half theirs.
ICNS_TYPES = [(b"icp4", 16), (b"ic11", 32), (b"icp5", 32), (b"ic12", 64), (b"icp6", 64), (b"ic07", 128),
              (b"ic13", 256), (b"ic08", 256), (b"ic14", 512), (b"ic09", 512), (b"ic10", 1024)]
PNG_PATH = REPO_ROOT / "packaging" / "linux" / "cumadh.png"
PNG_SIZE = 256


def supersample(size):
    """Samples per pixel along each axis at `size` pixels."""
    return 2 if size >= 1024 else 4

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
    n = supersample(size)
    step = 1.0 / (size * n)
    for py in range(size):
        for px in range(size):
            acc = [0.0, 0.0, 0.0, 0.0]
            for sy in range(n):
                for sx in range(n):
                    x = (px * n + sx + 0.5) * step
                    y = (py * n + sy + 0.5) * step
                    r, g, b, a = sample(x, y)
                    # Premultiplied while averaging, so edges do not darken.
                    acc[0] += r * a
                    acc[1] += g * a
                    acc[2] += b * a
                    acc[3] += a
            count = n * n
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


def encode_icns(images):
    """`images`: [(type, png bytes)]. The "icns" header with the file length, then each element
    as its type, its length (header included) and its PNG."""
    body = b"".join(kind + struct.pack(">I", 8 + len(png)) + png for kind, png in images)
    return b"icns" + struct.pack(">I", 8 + len(body)) + body


def decode_png_pixels(png):
    """(size, RGBA bytes) of a square PNG this script wrote (8-bit RGBA, filter type 0)."""
    (size,) = struct.unpack_from(">I", png, 16)  # IHDR width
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
    return size, b"".join(raw[y * stride + 1:(y + 1) * stride] for y in range(size))


def decode_ico_pixels(data):
    """{size: RGBA bytes} of an .ico this script wrote."""
    _, _, count = struct.unpack_from("<HHH", data, 0)
    result = {}
    for i in range(count):
        _, _, _, _, _, _, length, offset = struct.unpack_from("<BBBBHHII", data, 6 + 16 * i)
        size, pixels = decode_png_pixels(data[offset:offset + length])
        result[size] = pixels
    return result


def decode_icns_pixels(data):
    """[(type, size, RGBA bytes)] of an .icns this script wrote."""
    result = []
    pos = 8
    while pos < len(data):
        kind = data[pos:pos + 4]
        (length,) = struct.unpack_from(">I", data, pos + 4)
        size, pixels = decode_png_pixels(data[pos + 8:pos + length])
        result.append((kind, size, pixels))
        pos += length
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--check", action="store_true", help="compare with the committed icons")
    args = parser.parse_args()

    sizes = sorted(set(ICO_SIZES) | {size for _, size in ICNS_TYPES} | {PNG_SIZE})
    rendered = {size: render(size) for size in sizes}
    if args.check:
        expected = {
            ICO_PATH: lambda data: decode_ico_pixels(data) == {size: rendered[size] for size in ICO_SIZES},
            ICNS_PATH: lambda data: decode_icns_pixels(data) == [(kind, size, rendered[size])
                                                                 for kind, size in ICNS_TYPES],
            PNG_PATH: lambda data: decode_png_pixels(data) == (PNG_SIZE, rendered[PNG_SIZE]),
        }
        stale = [path for path, matches in expected.items() if not path.exists() or not matches(path.read_bytes())]
        for path in stale:
            print(f"{path.relative_to(REPO_ROOT)} differs; run tools/gen_icon.py")
        if stale:
            return 1
        print("icons up to date")
        return 0
    pngs = {size: encode_png(size, rendered[size]) for size in sizes}
    outputs = {
        ICO_PATH: encode_ico([(size, pngs[size]) for size in ICO_SIZES]),
        ICNS_PATH: encode_icns([(kind, pngs[size]) for kind, size in ICNS_TYPES]),
        PNG_PATH: pngs[PNG_SIZE],
    }
    for path, data in outputs.items():
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        print(f"wrote {path.relative_to(REPO_ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
