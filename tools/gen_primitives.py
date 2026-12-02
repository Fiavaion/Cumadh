#!/usr/bin/env python3
"""Generate the starter primitives, assets/starters/*.obj (fix request C-003, MUDBOX_PARITY §11
"Create menu: sphere, cube, plane, cylinder").

    python tools/gen_primitives.py           # writes assets/starters/{Plane,Cube,Sphere,Cylinder,Torus}.obj
    python tools/gen_primitives.py --check   # fails if a committed file differs from what this writes

Each is a sculpting base: all quads of even size, no poles, faces counter-clockwise from outside,
UVs in UDIM tile 1001 with a margin between charts, about 2 units across (the tutorial head's
size). The closed ones are manifold with no border; the plane's border is its only one.

- Plane: 2 x 2 in the XZ plane facing +Y, 32 x 32 quads, one chart.
- Cube: [-1, 1]^3, 16 x 16 quads a side, one chart a side (3 x 2).
- Sphere: the cube's grid pushed onto the unit sphere (makeQuadSphere(16) in
  src/core/mesh/primitives.cpp), one chart a side.
- Cylinder: radius 1, height 2 about Y; 64 quads around, 16 up; each cap a 16 x 16 grid mapped
  onto the disc (the elliptical grid mapping), so the caps have no pole and their rims are the
  side's. Three charts: the side cut down the back, and the two caps.
- Torus: ring radius 1, tube radius 0.4 about Y; 48 x 24 quads; one chart, cut around the inner
  equator and across the tube.

Generated, not modelled from anything: Cumadh's own work under its licence (assets/README.md).
"""

import argparse
import math
import pathlib
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
OUTPUT_DIR = REPO_ROOT / "assets" / "starters"
MARGIN = 0.02  # between charts, in UV units


class Builder:
    """Positions shared by key, UVs per (chart, key): a chart's insides share UVs, seams split them."""

    def __init__(self):
        self.positions, self.uvs, self.faces = [], [], []
        self._position_of, self._uv_of = {}, {}

    def corner(self, key, position, chart, uv):
        if key not in self._position_of:
            self._position_of[key] = len(self.positions)
            self.positions.append(position)
        uv_key = (chart, key, uv)
        if uv_key not in self._uv_of:
            self._uv_of[uv_key] = len(self.uvs)
            self.uvs.append(uv)
        return self._position_of[key], self._uv_of[uv_key]

    def quad(self, a, b, c, d):
        self.faces.append([a, b, c, d])


def cell(index, columns, rows):
    """The UV box (u0, v0, width, height) of chart `index` in a columns x rows layout."""
    w, h = 1.0 / columns, 1.0 / rows
    column, row = index % columns, index // columns
    return column * w + MARGIN, row * h + MARGIN, w - 2.0 * MARGIN, h - 2.0 * MARGIN


def cube_grid(n, place):
    """A cube's six sides of n x n quads, `place` mapping a point of [-1, 1]^3 to the surface."""
    b = Builder()
    # As tools/gen_tutorial_scene.py: a fixed axis at 0 or n and two in-plane axes ordered so
    # that u x v points outwards, which makes (u, v) quads counter-clockwise outside.
    sides = [(0, n, (1, 2)), (0, 0, (2, 1)), (1, n, (2, 0)), (1, 0, (0, 2)), (2, n, (0, 1)), (2, 0, (1, 0))]
    for side, (axis, value, (ua, va)) in enumerate(sides):
        u0, v0, w, h = cell(side, 3, 2)

        def corner(u, v):
            p = [0, 0, 0]
            p[axis], p[ua], p[va] = value, u, v
            key = tuple(p)
            return b.corner(key, place(tuple(2.0 * c / n - 1.0 for c in key)), side, (u0 + w * u / n, v0 + h * v / n))

        for v in range(n):
            for u in range(n):
                b.quad(corner(u, v), corner(u + 1, v), corner(u + 1, v + 1), corner(u, v + 1))
    return b


def plane(n=32):
    b = Builder()
    u0, v0, w, h = cell(0, 1, 1)

    def corner(i, j):  # x = i, z = -j: (i, j) counter-clockwise seen from +Y
        return b.corner((i, j), (2.0 * i / n - 1.0, 0.0, 1.0 - 2.0 * j / n), 0, (u0 + w * i / n, v0 + h * j / n))

    for j in range(n):
        for i in range(n):
            b.quad(corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1))
    return b


def sphere_point(p):
    length = math.sqrt(sum(c * c for c in p))
    return tuple(c / length for c in p)


def disc_point(x, y):
    """The elliptical grid mapping of the square [-1, 1]^2 onto the unit disc."""
    return x * math.sqrt(1.0 - 0.5 * y * y), y * math.sqrt(1.0 - 0.5 * x * x)


def cylinder(n=16, rows=16):
    """Caps of n x n quads; their rims (4n points) are the side's columns."""
    b = Builder()
    around = 4 * n
    # The cap grid's rim, counter-clockwise about +Y like the grid's (i, j) (grid_xz keeps the
    # orientation): up the i = n edge, then along j = n, down i = 0 and back along j = 0.
    rim = []
    for k in range(n):
        rim.append((n, k))
    for k in range(n):
        rim.append((n - k, n))
    for k in range(n):
        rim.append((0, n - k))
    for k in range(n):
        rim.append((k, 0))

    def grid_xz(i, j):
        x, y = disc_point(2.0 * i / n - 1.0, 2.0 * j / n - 1.0)
        return x, -y  # grid j runs towards -z

    side_u0, side_v0, side_w, side_h = MARGIN, 0.5 + MARGIN, 1.0 - 2.0 * MARGIN, 0.5 - 2.0 * MARGIN
    # The side's chart keeps its proportions: circumference 2 pi against height 2.
    side_h = min(side_h, side_w * 2.0 / (2.0 * math.pi))
    cap_size = 0.5 - 2.0 * MARGIN
    caps = {+1: (MARGIN, MARGIN), -1: (0.5 + MARGIN, MARGIN)}

    def cap_corner(top, i, j):
        x, z = grid_xz(i, j)
        y = 1.0 if top > 0 else -1.0
        key = ("rim", top, i, j) if i in (0, n) or j in (0, n) else ("cap", top, i, j)
        cu, cv = caps[top]
        u = 0.5 * (x + 1.0) if top > 0 else 0.5 * (1.0 - x)  # the bottom cap seen from below
        v = 0.5 * (1.0 - z)
        return b.corner(key, (x, y, z), ("cap", top), (cu + cap_size * u, cv + cap_size * v))

    for top in (+1, -1):
        for j in range(n):
            for i in range(n):
                q = [cap_corner(top, i, j), cap_corner(top, i + 1, j), cap_corner(top, i + 1, j + 1),
                     cap_corner(top, i, j + 1)]
                b.quad(*(q if top > 0 else q[::-1]))  # (i, j) is counter-clockwise from +Y

    def side_corner(k, r):
        i, j = rim[k % around]
        x, z = grid_xz(i, j)
        y = 2.0 * r / rows - 1.0
        if r == rows:
            key = ("rim", +1, i, j)
        elif r == 0:
            key = ("rim", -1, i, j)
        else:
            key = ("side", k % around, r)
        # Going round the rim counter-clockwise from +Y runs left to right seen from outside.
        return b.corner(key, (x, y, z), "side", (side_u0 + side_w * k / around, side_v0 + side_h * r / rows))

    for r in range(rows):
        for k in range(around):
            b.quad(side_corner(k, r), side_corner(k + 1, r), side_corner(k + 1, r + 1), side_corner(k, r + 1))
    return b


def torus(ring=48, tube=24, ring_radius=1.0, tube_radius=0.4):
    b = Builder()
    u0, v0, w, h = cell(0, 1, 1)
    h = min(h, w * tube_radius / ring_radius)  # in proportion: the tube's circumference against the ring's

    def corner(i, j):
        a = 2.0 * math.pi * i / ring  # around Y
        t = 2.0 * math.pi * j / tube  # around the tube, 0 at the inner equator
        r = ring_radius - tube_radius * math.cos(t)
        position = (r * math.cos(a), -tube_radius * math.sin(t), -r * math.sin(a))
        return b.corner((i % ring, j % tube), position, 0, (u0 + w * i / ring, v0 + h * j / tube))

    for j in range(tube):
        for i in range(ring):
            b.quad(corner(i, j), corner(i + 1, j), corner(i + 1, j + 1), corner(i, j + 1))
    return b


PRIMITIVES = {
    "plane": ("Plane", plane, False),
    "cube": ("Cube", lambda: cube_grid(16, lambda p: p), True),
    "sphere": ("Sphere", lambda: cube_grid(16, sphere_point), True),
    "cylinder": ("Cylinder", cylinder, True),
    "torus": ("Torus", torus, True),
}


def check_mesh(name, b, closed):
    """All quads, every edge used once each way (closed) or a border's once, faces facing out."""
    directed = {}
    for f, face in enumerate(b.faces):
        assert len(face) == 4, f"{name}: face {f} is not a quad"
        ps = [p for p, _ in face]
        assert len(set(ps)) == 4, f"{name}: face {f} repeats a vertex"
        for k in range(4):
            edge = (ps[k], ps[(k + 1) % 4])
            assert edge not in directed, f"{name}: edge {edge} twice in one direction (flipped face)"
            directed[edge] = f
    borders = [e for e in directed if (e[1], e[0]) not in directed]
    if closed:
        assert not borders, f"{name}: {len(borders)} border edges on a closed mesh"
        # Outwards: the signed volume of a closed mesh wound counter-clockwise outside is positive.
        volume = 0.0
        for face in b.faces:
            a = b.positions[face[0][0]]
            for k in (1, 2):
                p, q = b.positions[face[k][0]], b.positions[face[k + 1][0]]
                volume += (a[0] * (p[1] * q[2] - p[2] * q[1]) - a[1] * (p[0] * q[2] - p[2] * q[0]) +
                           a[2] * (p[0] * q[1] - p[1] * q[0])) / 6.0
        assert volume > 0.0, f"{name}: faces wind inwards (volume {volume})"
    else:
        assert borders, f"{name}: an open mesh with no border"
    for u, v in b.uvs:
        assert 0.0 < u < 1.0 and 0.0 < v < 1.0, f"{name}: UV ({u}, {v}) outside tile 1001"
    used = {p for face in b.faces for p, _ in face}
    assert len(used) == len(b.positions), f"{name}: unused vertices"


def obj_text(name, label, b):
    lines = [
        f"# Cumadh starter primitive: {label}. {len(b.positions)} vertices, {len(b.faces)} quads.\n",
        "# Generated by tools/gen_primitives.py; change it only through the script.\n",
        f"o {label}\n",
    ]
    lines += [f"v {x:.6f} {y:.6f} {z:.6f}\n" for x, y, z in b.positions]
    lines += [f"vt {u:.6f} {v:.6f}\n" for u, v in b.uvs]
    lines += ["f " + " ".join(f"{p + 1}/{t + 1}" for p, t in face) + "\n" for face in b.faces]
    return "".join(lines).replace("-0.000000", "0.000000")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="compare with the committed files, write nothing")
    args = parser.parse_args()
    stale = []
    for name, (label, build, closed) in PRIMITIVES.items():
        mesh = build()
        check_mesh(name, mesh, closed)
        text = obj_text(name, label, mesh)
        path = OUTPUT_DIR / f"{label}.obj"  # one object, named after its file: the menu's name
        if args.check:
            if not path.is_file() or path.read_text(encoding="ascii") != text:
                stale.append(path)
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="ascii", newline="\n")
        print(f"{path.relative_to(REPO_ROOT)}: {len(mesh.positions)} vertices, {len(mesh.faces)} quads, "
              f"{len(mesh.uvs)} UVs")
    if stale:
        print("out of date (run python tools/gen_primitives.py):", *map(str, stale), sep="\n  ")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
