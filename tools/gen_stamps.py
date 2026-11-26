#!/usr/bin/env python3
"""Generate Cumadh's default stamp and stencil libraries (MUDBOX_PARITY §5).

    python tools/gen_stamps.py            # write assets/stamps and assets/stencils
    python tools/gen_stamps.py --check    # exit 1 if a committed image's pixels differ

Every image is drawn procedurally by this script from integer-hash noise, distance
fields and simple patterns. Nothing is copied or traced from Autodesk's (or anyone
else's) alphas: the libraries follow the *kinds* of alpha a sculpting program ships
(round, square, noise, crater, scales, fabric, skin pores, wrinkles, rocks, cracks),
with Cumadh's own drawings. They are Apache-2.0 like the rest of the repository
(assets/README.md).

Output, all 8-bit greyscale PNG (white = full effect, black = none):
  assets/stamps/*.png     256 x 256, faded to black at the border so a single dab
                          leaves no square edge
  assets/stencils/*.png   512 x 512, seamlessly tileable (the stencil Tile option)
  assets/{stamps,stencils}/index.json   name, file, description and tags per image,
                          in the cumadh-alpha-library format (src/sculpt/alpha_library.h)
  tests/data/alphas/{stamps,stencils}/*.pgm   decoded copies (binary PGM, P5) of the
                          images the golden stroke fixtures use (GOLDEN_COPIES): the
                          headless tests replay stamped and stencilled strokes with the
                          same pixels the app decodes from the PNGs, without an image
                          codec in the core (src/sculpt/stroke_fixture.h)

Determinism: the noise is an integer hash (no random module, no seeds from the
clock) and the maths is Python floats, so the same script gives the same pixels. The
PNG bytes also depend on the zlib build (its deflate output is not specified
byte-for-byte), so --check compares decoded pixels, not files.

Standard library only (zlib, struct, math, json).
"""

import argparse
import functools
import json
import math
import pathlib
import struct
import sys
import zlib

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
STAMP_SIZE = 256
STENCIL_SIZE = 512


# ---- PNG -------------------------------------------------------------------------

def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def _filter_row(kind, row, prev):
    out = bytearray(len(row))
    for i, x in enumerate(row):
        a = row[i - 1] if i > 0 else 0
        b = prev[i]
        c = prev[i - 1] if i > 0 else 0
        if kind == 0:
            predictor = 0
        elif kind == 1:
            predictor = a
        elif kind == 2:
            predictor = b
        elif kind == 3:
            predictor = (a + b) // 2
        else:
            predictor = _paeth(a, b, c)
        out[i] = (x - predictor) & 0xFF
    return out


def _unfilter_row(kind, data, prev):
    row = bytearray(len(data))
    for i, x in enumerate(data):
        a = row[i - 1] if i > 0 else 0
        b = prev[i]
        c = prev[i - 1] if i > 0 else 0
        if kind == 0:
            predictor = 0
        elif kind == 1:
            predictor = a
        elif kind == 2:
            predictor = b
        elif kind == 3:
            predictor = (a + b) // 2
        else:
            predictor = _paeth(a, b, c)
        row[i] = (x + predictor) & 0xFF
    return row


def _chunk(tag, payload):
    return (struct.pack(">I", len(payload)) + tag + payload +
            struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF))


def encode_png(width, height, pixels):
    """8-bit greyscale PNG; each row takes the filter with the smallest sum of
    absolute residuals (the usual heuristic)."""
    raw = bytearray()
    prev = bytearray(width)
    for y in range(height):
        row = bytearray(pixels[y * width:(y + 1) * width])
        best = None
        for kind in range(5):
            filtered = _filter_row(kind, row, prev)
            cost = sum(v if v < 128 else 256 - v for v in filtered)
            if best is None or cost < best[0]:
                best = (cost, kind, filtered)
        raw.append(best[1])
        raw += best[2]
        prev = row
    header = struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)  # 8-bit grey
    return (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", header) +
            _chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + _chunk(b"IEND", b""))


def decode_png(data):
    """Decodes the PNGs encode_png writes (8-bit greyscale, not interlaced)."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, width, height = 8, b"", 0, 0
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        payload = data[pos + 8:pos + 8 + length]
        if tag == b"IHDR":
            width, height, depth, colour, _, _, interlace = struct.unpack(">IIBBBBB", payload)
            if depth != 8 or colour != 0 or interlace != 0:
                raise ValueError("only 8-bit greyscale, non-interlaced PNGs are supported")
        elif tag == b"IDAT":
            idat += payload
        pos += 12 + length
    raw = zlib.decompress(idat)
    pixels = bytearray()
    prev = bytearray(width)
    for y in range(height):
        start = y * (width + 1)
        row = _unfilter_row(raw[start], raw[start + 1:start + 1 + width], prev)
        pixels += row
        prev = row
    return width, height, bytes(pixels)


# ---- Noise and helpers -------------------------------------------------------------

def hash01(x, y, seed):
    """A float in [0, 1) from integer lattice coordinates (a 32-bit integer hash)."""
    h = (x * 374761393 + y * 668265263 + seed * 2246822519) & 0xFFFFFFFF
    h = ((h ^ (h >> 13)) * 1274126177) & 0xFFFFFFFF
    h ^= h >> 16
    return h / 4294967296.0


def smooth(t):
    return t * t * (3.0 - 2.0 * t)


def smoothstep(edge0, edge1, x):
    t = min(max((x - edge0) / (edge1 - edge0), 0.0), 1.0)
    return smooth(t)


def value_noise(x, y, seed, period):
    """Value noise at (x, y) in lattice units; the lattice repeats every `period` cells
    when period > 0 (for tileable stencils)."""
    x0, y0 = math.floor(x), math.floor(y)
    fx, fy = smooth(x - x0), smooth(y - y0)

    def at(ix, iy):
        if period:
            ix, iy = ix % period, iy % period
        return hash01(ix, iy, seed)

    top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * fx
    bottom = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * fx
    return top + (bottom - top) * fy


def fbm(u, v, seed, cells, octaves, tile):
    """Fractal noise at (u, v) in [0, 1)^2, `cells` lattice cells across at the first
    octave; roughly in [0, 1]."""
    total, amplitude, norm = 0.0, 1.0, 0.0
    for octave in range(octaves):
        n = cells << octave
        total += amplitude * value_noise(u * n, v * n, seed + octave, n if tile else 0)
        norm += amplitude
        amplitude *= 0.5
    return total / norm


@functools.lru_cache(maxsize=None)
def cell_points(cells, seed):
    """One jittered feature point per cell of a cells x cells grid over [0, 1)^2 (cached:
    every pixel of an image asks for the same grid)."""
    return [[((i + 0.1 + 0.8 * hash01(i, j, seed)) / cells, (j + 0.1 + 0.8 * hash01(i, j, seed + 7)) / cells)
             for j in range(cells)] for i in range(cells)]


def voronoi(u, v, points, cells):
    """(F1, F2): the distances to the nearest and second-nearest feature points, in
    cell units, with the grid wrapped (tileable)."""
    ci, cj = int(u * cells), int(v * cells)
    f1, f2 = 9.0, 9.0
    for di in (-1, 0, 1):
        for dj in (-1, 0, 1):
            i, j = ci + di, cj + dj
            px, py = points[i % cells][j % cells]
            px += math.floor(i / cells)
            py += math.floor(j / cells)
            d = math.hypot(u - px, v - py) * cells
            if d < f1:
                f1, f2 = d, f1
            elif d < f2:
                f2 = d
    return f1, f2


def round_mask(u, v, inner=0.55, outer=0.98):
    """1 inside radius `inner`, fading smoothly to 0 at `outer` (radius 1 = the
    square's inscribed circle)."""
    r = math.hypot(2.0 * u - 1.0, 2.0 * v - 1.0)
    return 1.0 - smoothstep(inner, outer, r)


# ---- The images ----------------------------------------------------------------------
# Each takes (u, v) in [0, 1)^2 (u right, v down) and returns a value in [0, 1].

def round_soft(u, v):
    r = math.hypot(2.0 * u - 1.0, 2.0 * v - 1.0)
    return (1.0 - r * r) ** 2 if r < 1.0 else 0.0


def round_hard(u, v):
    r = math.hypot(2.0 * u - 1.0, 2.0 * v - 1.0)
    return 1.0 - smoothstep(0.86, 0.9, r)


def square(u, v):
    d = max(abs(2.0 * u - 1.0), abs(2.0 * v - 1.0))
    return 1.0 - smoothstep(0.76, 0.8, d)


def noise_stamp(u, v):
    return fbm(u, v, 11, 4, 5, False) * round_mask(u, v)


def crater(u, v):
    r = math.hypot(2.0 * u - 1.0, 2.0 * v - 1.0)
    rim = math.exp(-((r - 0.58) / 0.14) ** 2)
    floor_level = 0.18 * (1.0 - smoothstep(0.0, 0.5, r))
    return min(1.0, rim + floor_level) * (1.0 - smoothstep(0.85, 0.98, r))


def scales_pattern(u, v, rows):
    """Overlapping fish scales: rows of discs, each row offset by half a scale and laid
    over the row above it. A scale rises from its covered top to its free bottom edge,
    so every row ends in a step down onto the next."""
    radius = 0.75  # in scale widths; large enough that the discs leave no gaps
    y = v * rows
    value = 0.0
    for row in (math.floor(y) - 1, math.floor(y), math.floor(y) + 1):  # lower rows on top
        x = u * rows - 0.5 * (row % 2)
        row_value = None
        for column in (math.floor(x) - 1, math.floor(x), math.floor(x) + 1):
            dx, dy = x - (column + 0.5), y - (row + 0.5)
            r = math.hypot(dx, dy)
            if r < radius:
                height = (0.3 + 0.7 * smoothstep(-radius, 0.8 * radius, dy)) * smoothstep(radius, radius - 0.1, r)
                row_value = height if row_value is None else max(row_value, height)
        if row_value is not None:
            value = row_value
    return value


def fabric_pattern(u, v, threads):
    """A plain weave: warp and weft threads crossing over and under each other."""
    x, y = u * threads, v * threads
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x - ix, y - iy
    warp = math.sin(math.pi * fx) ** 0.7        # a thread along v, rounded across
    weft = math.sin(math.pi * fy) ** 0.7        # a thread along u
    warp_on_top = (ix + iy) % 2 == 0
    # The thread on top is full height at the crossing and dips towards the next one.
    warp_h = warp * (0.6 + 0.4 * math.sin(math.pi * fy) if warp_on_top else 0.55)
    weft_h = weft * (0.55 if warp_on_top else 0.6 + 0.4 * math.sin(math.pi * fx))
    return max(warp_h, weft_h)


def pores_pattern(u, v, cells, seed):
    points = cell_points(cells, seed)
    f1, _ = voronoi(u, v, points, cells)
    size = 0.14 + 0.1 * hash01(int(u * cells), int(v * cells), seed + 3)
    return math.exp(-(f1 / size) ** 2)


def wrinkles(u, v):
    """Parallel creases that wander a little, strongest in the middle."""
    total = 0.0
    for k in range(5):
        centre = 0.26 + 0.12 * k + 0.035 * math.sin(6.0 * u + 1.7 * k)
        width = 0.012 + 0.006 * hash01(k, 0, 5)
        length = 1.0 - smoothstep(0.25 + 0.03 * k, 0.45, abs(u - 0.5))
        total = max(total, math.exp(-((v - centre) / width) ** 2) * length)
    return total * round_mask(u, v, 0.5, 0.95)


def rocks_pattern(u, v, cells, seed, tile):
    points = cell_points(cells, seed)
    f1, f2 = voronoi(u, v, points, cells)
    edge = smoothstep(0.0, 0.25, f2 - f1)          # dark gaps between stones
    dome = 1.0 - 0.45 * min(f1, 1.0)               # each stone rounded
    grain = fbm(u, v, seed + 20, 8, 3, tile)
    return edge * dome * (0.8 + 0.2 * grain)


def cracks_pattern(u, v, cells, seed):
    points = cell_points(cells, seed)
    f1, f2 = voronoi(u, v, points, cells)
    return math.exp(-((f2 - f1) / 0.06) ** 2)


STAMPS = [
    ("Round Soft", "round_soft", "A round alpha with a wide, soft edge.", ["basic", "round", "soft"],
     round_soft),
    ("Round Hard", "round_hard", "A round alpha with a crisp edge.", ["basic", "round", "hard"], round_hard),
    ("Square", "square", "A square alpha with slightly softened edges.", ["basic", "square", "hard"], square),
    ("Noise", "noise", "Fractal value noise in a soft round mask, for breaking up surfaces.",
     ["noise", "organic"], noise_stamp),
    ("Crater", "crater", "A raised ring around a shallow centre.", ["shape", "crater"], crater),
    ("Scales", "scales", "Overlapping reptile or fish scales.", ["pattern", "creature", "scales"],
     lambda u, v: scales_pattern(u, v, 6) * round_mask(u, v)),
    ("Fabric", "fabric", "A plain weave of crossing threads.", ["pattern", "fabric", "cloth"],
     lambda u, v: fabric_pattern(u, v, 10) * round_mask(u, v)),
    ("Skin Pores", "skin_pores", "Small scattered dots for skin pores (use with Invert to press them in).",
     ["pattern", "skin", "pores"], lambda u, v: pores_pattern(u, v, 14, 31) * round_mask(u, v)),
    ("Wrinkles", "wrinkles", "Five parallel creases for skin folds.", ["skin", "wrinkles"], wrinkles),
    ("Rocks", "rocks", "Rounded stones with gaps between them.", ["pattern", "rock", "stone"],
     lambda u, v: rocks_pattern(u, v, 5, 41, False) * round_mask(u, v)),
    ("Cracks", "cracks", "A network of thin cracks.", ["pattern", "crack", "stone"],
     lambda u, v: cracks_pattern(u, v, 5, 51) * round_mask(u, v)),
]

STENCILS = [
    ("Noise", "noise", "Tileable fractal noise.", ["noise", "organic", "tileable"],
     lambda u, v: fbm(u, v, 61, 4, 5, True)),
    ("Scales", "scales", "Tileable overlapping scales.", ["pattern", "creature", "scales", "tileable"],
     lambda u, v: scales_pattern(u, v, 8)),
    ("Fabric", "fabric", "A tileable plain weave.", ["pattern", "fabric", "cloth", "tileable"],
     lambda u, v: fabric_pattern(u, v, 16)),
    ("Skin Pores", "skin_pores", "Tileable scattered pores.", ["pattern", "skin", "pores", "tileable"],
     lambda u, v: pores_pattern(u, v, 24, 71)),
    ("Rocks", "rocks", "Tileable cobbles.", ["pattern", "rock", "stone", "tileable"],
     lambda u, v: rocks_pattern(u, v, 6, 81, True)),
    ("Cracks", "cracks", "Tileable cracked ground.", ["pattern", "crack", "stone", "tileable"],
     lambda u, v: cracks_pattern(u, v, 6, 91)),
]


# The images the golden stroke fixtures name (tests/sculpt/alpha_golden_test.cpp and the
# default Spray, Repeat and Imprint presets), copied as PGM for the headless tests.
GOLDEN_COPIES = {
    "stamp": ["round_soft", "crater", "scales"],
    "stencil": ["noise"],
}


def encode_pgm(width, height, pixels):
    return b"P5\n%d %d\n255\n" % (width, height) + pixels


def golden_copy(kind, stem, size, pixels, check):
    path = REPO_ROOT / "tests" / "data" / "alphas" / (kind + "s") / (stem + ".pgm")
    data = encode_pgm(size, size, pixels)
    if check:
        if not path.exists() or path.read_bytes() != data:
            print(f"{path.relative_to(REPO_ROOT)}: differs")
            return 1
        return 0
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    print(f"{path.relative_to(REPO_ROOT)}: {len(data)} bytes")
    return 0


def render(function, size):
    pixels = bytearray(size * size)
    for y in range(size):
        v = (y + 0.5) / size
        for x in range(size):
            value = function((x + 0.5) / size, v)
            pixels[y * size + x] = int(round(min(max(value, 0.0), 1.0) * 255.0))
    return bytes(pixels)


def library(kind, folder, size, images, check):
    folder.mkdir(parents=True, exist_ok=True)
    entries, failures = [], 0
    for name, stem, description, tags, function in images:
        file_name = stem + ".png"
        pixels = render(function, size)
        path = folder / file_name
        if check:
            if not path.exists():
                print(f"{path.relative_to(REPO_ROOT)}: missing")
                failures += 1
            elif decode_png(path.read_bytes()) != (size, size, pixels):
                print(f"{path.relative_to(REPO_ROOT)}: pixels differ")
                failures += 1
        else:
            path.write_bytes(encode_png(size, size, pixels))
            print(f"{path.relative_to(REPO_ROOT)}: {path.stat().st_size} bytes")
        if stem in GOLDEN_COPIES[kind]:
            failures += golden_copy(kind, stem, size, pixels, check)
        entries.append({"name": name, "file": file_name, "description": description, "tags": tags})
    index = json.dumps({"format": "cumadh-alpha-library", "version": 1, "kind": kind, "entries": entries},
                       indent=2, ensure_ascii=False) + "\n"
    index_path = folder / "index.json"
    if check:
        if not index_path.exists() or index_path.read_text(encoding="utf-8") != index:
            print(f"{index_path.relative_to(REPO_ROOT)}: differs")
            failures += 1
    else:
        with open(index_path, "w", encoding="utf-8", newline="\n") as stream:
            stream.write(index)
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true",
                        help="compare the committed images and indexes with freshly generated ones")
    args = parser.parse_args()
    failures = library("stamp", REPO_ROOT / "assets" / "stamps", STAMP_SIZE, STAMPS, args.check)
    failures += library("stencil", REPO_ROOT / "assets" / "stencils", STENCIL_SIZE, STENCILS, args.check)
    if args.check:
        print("up to date" if failures == 0 else f"{failures} file(s) out of date; run tools/gen_stamps.py")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
