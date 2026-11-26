#!/usr/bin/env python3
"""Generate Cumadh's default studio environment (MUDBOX_PARITY §10 "IBL from EXR"; ADR-018).

    python tools/gen_environment.py            # write assets/environments/studio.exr
    python tools/gen_environment.py --check    # exit 1 if the committed file's pixels differ

The lit viewport lights models with an environment image (image-based lighting). Cumadh
ships no third-party HDRI: this script paints a photographic-studio-like panorama from
simple shapes, so the image is Cumadh's own (Apache-2.0, assets/README.md):
  - a soft grey "cyclorama": brighter towards the ceiling, a slightly darker floor;
  - a large warm softbox in front, upper left (the key, from the default camera's side);
  - a tall cool strip light on the right (the fill);
  - two strip lights behind, left and right (rims);
  - a dim overhead panel.
Radiance is linear (scene-referred): the softboxes are 4-20 times the walls.

Output: a 512 x 256 equirectangular OpenEXR image, half-float B, G, R, ZIPS compression
(one scanline per zlib block), linear (no colour tag: Cumadh, OpenImageIO and every EXR
reader treat untagged float EXR as linear). Layout as render/ibl.h reads it: +Y up,
u = 0.5 + atan2(x, -z) / 2pi (the centre column is -Z, what the default camera sees
behind the model), v = acos(y) / pi (row 0 at the zenith).

The EXR writer is below (single-part scanline, the format in "OpenEXR File Layout",
openexr.com): standard library only (struct, zlib, math). --check decodes the committed
file with the same layout and compares half values, so a different zlib build (whose
deflate bytes are not specified) does not fail it.
"""

import argparse
import math
import pathlib
import struct
import sys
import zlib

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
OUTPUT = REPO_ROOT / "assets" / "environments" / "studio.exr"
WIDTH = 512
HEIGHT = 256
CHANNELS = ("B", "G", "R")  # EXR stores channels sorted by name
HALF = 1  # EXR pixel type
ZIPS = 2  # EXR compression: zlib, one scanline per block


def direction(u, v):
    """The unit direction of equirect coordinates (u, v), as render/ibl.cpp directionOfEquirect."""
    phi = (u - 0.5) * 2.0 * math.pi
    theta = v * math.pi
    return (math.sin(theta) * math.sin(phi), math.cos(theta), -math.sin(theta) * math.cos(phi))


def smoothstep(edge0, edge1, x):
    t = min(1.0, max(0.0, (x - edge0) / (edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def normalise(v):
    length = math.sqrt(sum(c * c for c in v))
    return tuple(c / length for c in v)


def softbox(d, centre, up, half_width, half_height, softness):
    """1 inside a rectangle of angular half sizes (radians) facing the origin from `centre`,
    fading out over `softness` radians; 0 elsewhere."""
    centre = normalise(centre)
    facing = sum(a * b for a, b in zip(d, centre))
    if facing <= 0.0:
        return 0.0
    right = normalise((up[1] * centre[2] - up[2] * centre[1], up[2] * centre[0] - up[0] * centre[2],
                       up[0] * centre[1] - up[1] * centre[0]))
    true_up = (centre[1] * right[2] - centre[2] * right[1], centre[2] * right[0] - centre[0] * right[2],
               centre[0] * right[1] - centre[1] * right[0])
    x = math.atan2(sum(a * b for a, b in zip(d, right)), facing)
    y = math.atan2(sum(a * b for a, b in zip(d, true_up)), facing)
    return (1.0 - smoothstep(half_width - softness, half_width, abs(x))) * \
        (1.0 - smoothstep(half_height - softness, half_height, abs(y)))


LIGHTS = [
    # centre (towards the light), up, half width, half height, softness, radiance (R, G, B)
    ((-0.55, 0.55, 0.65), (0.0, 1.0, 0.0), 0.42, 0.32, 0.12, (6.0, 5.5, 4.8)),      # key: warm, front left
    ((1.0, 0.15, 0.1), (0.0, 1.0, 0.0), 0.12, 0.55, 0.06, (2.2, 2.5, 2.9)),          # fill: cool strip, right
    ((-0.6, 0.3, -0.8), (0.0, 1.0, 0.0), 0.08, 0.45, 0.04, (3.2, 3.2, 3.2)),         # rim: back left
    ((0.6, 0.3, -0.8), (0.0, 1.0, 0.0), 0.08, 0.45, 0.04, (2.8, 2.9, 3.1)),          # rim: back right
    ((0.0, 1.0, 0.0), (0.0, 0.0, -1.0), 0.35, 0.35, 0.15, (1.0, 1.0, 1.0)),          # overhead panel
]


def radiance(d):
    y = d[1]
    if y >= 0.0:  # walls brightening towards the ceiling
        wall = 0.16 + 0.14 * smoothstep(0.0, 1.0, y)
    else:  # the floor, darker towards the nadir, with a soft line where it meets the wall
        wall = 0.12 - 0.06 * smoothstep(0.0, 1.0, -y)
    colour = [wall * 1.0, wall * 0.99, wall * 0.97]
    for centre, up, half_width, half_height, softness, light in LIGHTS:
        weight = softbox(d, centre, up, half_width, half_height, softness)
        if weight > 0.0:
            colour = [c + weight * l for c, l in zip(colour, light)]
    return colour


def render():
    """Rows (top first) of (R, G, B) linear radiance per pixel."""
    rows = []
    for row in range(HEIGHT):
        pixels = []
        for column in range(WIDTH):
            pixels.append(radiance(direction((column + 0.5) / WIDTH, (row + 0.5) / HEIGHT)))
        rows.append(pixels)
    return rows


def half_bits(value):
    return struct.unpack("<H", struct.pack("<e", value))[0]


def scanline_bytes(pixels):
    """One uncompressed scanline: each channel (B, G, R) for every pixel, little-endian halves."""
    out = bytearray()
    for channel in (2, 1, 0):  # B, G, R from (R, G, B)
        for pixel in pixels:
            out += struct.pack("<H", half_bits(pixel[channel]))
    return bytes(out)


def zip_compress(raw):
    """OpenEXR's ZIP filter: bytes split into even and odd halves, delta-coded, deflated."""
    reordered = bytearray(raw[0::2] + raw[1::2])
    for i in range(len(reordered) - 1, 0, -1):
        reordered[i] = (reordered[i] - reordered[i - 1] + 128) & 0xFF
    return zlib.compress(bytes(reordered), 9)


def zip_decompress(data, size):
    reordered = bytearray(zlib.decompress(data))
    for i in range(1, len(reordered)):
        reordered[i] = (reordered[i] + reordered[i - 1] - 128) & 0xFF
    half = (size + 1) // 2
    raw = bytearray(size)
    raw[0::2] = reordered[:half]
    raw[1::2] = reordered[half:]
    return bytes(raw)


def attribute(name, kind, value):
    return name.encode() + b"\0" + kind.encode() + b"\0" + struct.pack("<i", len(value)) + value


def exr_bytes(rows):
    channels = b"".join(name.encode() + b"\0" + struct.pack("<iB3xii", HALF, 0, 1, 1) for name in CHANNELS) + b"\0"
    window = struct.pack("<iiii", 0, 0, WIDTH - 1, HEIGHT - 1)
    header = b"".join([
        attribute("channels", "chlist", channels),
        attribute("compression", "compression", struct.pack("<B", ZIPS)),
        attribute("dataWindow", "box2i", window),
        attribute("displayWindow", "box2i", window),
        attribute("lineOrder", "lineOrder", struct.pack("<B", 0)),
        attribute("pixelAspectRatio", "float", struct.pack("<f", 1.0)),
        attribute("screenWindowCenter", "v2f", struct.pack("<ff", 0.0, 0.0)),
        attribute("screenWindowWidth", "float", struct.pack("<f", 1.0)),
    ]) + b"\0"
    magic = struct.pack("<iI", 20000630, 2)  # version 2, single-part scanline
    chunks = []
    for y, pixels in enumerate(rows):
        raw = scanline_bytes(pixels)
        packed = zip_compress(raw)
        data = packed if len(packed) < len(raw) else raw  # stored raw when deflate does not help
        chunks.append(struct.pack("<ii", y, len(data)) + data)
    offset = len(magic) + len(header) + 8 * len(chunks)
    table = bytearray()
    for chunk in chunks:
        table += struct.pack("<Q", offset)
        offset += len(chunk)
    return magic + header + bytes(table) + b"".join(chunks)


def read_halves(path):
    """The half values of a file this script wrote, scanline by scanline (B, G, R planes)."""
    data = path.read_bytes()
    # Walk the attributes: name\0 type\0 size value, until an empty name.
    at = 8
    while data[at] != 0:
        name_end = data.index(b"\0", at)
        type_end = data.index(b"\0", name_end + 1)
        size = struct.unpack_from("<i", data, type_end + 1)[0]
        at = type_end + 5 + size
    at += 1
    offsets = struct.unpack_from("<%dQ" % HEIGHT, data, at)
    raw_size = WIDTH * len(CHANNELS) * 2
    lines = []
    for offset in offsets:
        _, size = struct.unpack_from("<ii", data, offset)
        payload = data[offset + 8:offset + 8 + size]
        raw = payload if size == raw_size else zip_decompress(payload, raw_size)
        lines.append(struct.unpack("<%dH" % (WIDTH * len(CHANNELS)), raw))
    return lines


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="compare the committed file instead of writing it")
    args = parser.parse_args()
    rows = render()
    if args.check:
        expected = [struct.unpack("<%dH" % (WIDTH * 3), scanline_bytes(pixels)) for pixels in rows]
        if read_halves(OUTPUT) != expected:
            print(f"{OUTPUT} differs from what tools/gen_environment.py paints", file=sys.stderr)
            return 1
        print(f"{OUTPUT}: matches")
        return 0
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_bytes(exr_bytes(rows))
    print(f"wrote {OUTPUT} ({OUTPUT.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
