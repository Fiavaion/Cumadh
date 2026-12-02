"""Build Cumadh's own animal starter base meshes (fix request C-003) and write them to
assets/starters as OBJ. Run inside Blender (5.3 or newer), from the repository root:

    blender -b --factory-startup --python tools/build_animal_starters.py -- assets/starters [name ...]

Each animal is a skeleton: points with a radius (two radii where the cross-section is oval: x
across the body, then the other way) joined by edges for the spine, neck, head, legs, tail,
ears, horns and fins. Then, in Blender:

1. spheres along every edge, radii blended from end to end, make tapered tubes (ANIMALS sizes
   are the finished sizes: the union is exact);
2. their union as a signed-distance grid, with the creases where tubes meet filled in (SDF
   Grid Fillet), meshed as one closed surface and smoothed a little;
3. QuadriFlow, mirrored about x = 0, rebuilds it as even quads; the seam it leaves is welded;
4. any quads folded over in a tight groove are relaxed out, and the whole is relaxed lightly;
5. checks: one closed piece, all quads, nothing folded, about the target count. A QuadriFlow
   seed that fails them gives way to the next; if none passes, the animal is not written;
6. Smart UV Project, and an OBJ named after the menu name.

Blender's axes: X across (the mirror), -Y the front, Z up; written as Y-up OBJ facing +Z like
the other starters, in real-world size (metres). A feature thinner than about two quads (an ear
tip, a toe) or two parts that nearly touch at the mirror (ear bases) make QuadriFlow fail: give
it more quads or thicken the feature.

Generated from the coordinates below, not modelled on or traced from any other mesh: Cumadh's
own work under its licence (assets/README.md). Change them only through this script.
"""

import math
import pathlib
import sys

import bmesh
import bpy
from mathutils import Vector

VOXELS = 300  # grid cells across the longest side
SEEDS = 8
FILLET_ITERATIONS = 5  # more fills the body out past the radii given

# Each animal: {point: (x, y, z, radius) or (x, y, z, rx, ry)} and [edges] between points. A
# point whose name ends in ".L" (x > 0) gets a mirrored ".R" twin, and so do its edges.


def animal(points, edges):
    return points, edges


DOG = animal(
    {
        "tail_tip": (0, 0.50, 0.43, 0.014),
        "tail_mid": (0, 0.40, 0.47, 0.024),
        "tail_base": (0, 0.29, 0.48, 0.032),
        "hips": (0, 0.20, 0.45, 0.085, 0.10),
        "waist": (0, 0.06, 0.46, 0.075, 0.085),
        "ribs": (0, -0.08, 0.43, 0.095, 0.125),
        "chest": (0, -0.19, 0.42, 0.095, 0.13),
        "neck_base": (0, -0.27, 0.50, 0.08),
        "neck": (0, -0.32, 0.58, 0.065),
        "skull": (0, -0.36, 0.65, 0.075),
        "brow": (0, -0.42, 0.645, 0.06),
        "muzzle": (0, -0.49, 0.62, 0.04, 0.038),
        "nose": (0, -0.54, 0.62, 0.026),
        "jaw": (0, -0.45, 0.595, 0.035),
        "ear_base.L": (0.045, -0.345, 0.70, 0.03, 0.02),
        "ear_tip.L": (0.07, -0.335, 0.78, 0.018, 0.014),
        "shoulder.L": (0.07, -0.18, 0.40, 0.055),
        "elbow.L": (0.07, -0.16, 0.26, 0.035),
        "wrist.L": (0.07, -0.18, 0.09, 0.024),
        "paw.L": (0.07, -0.21, 0.025, 0.028, 0.022),
        "hip.L": (0.07, 0.19, 0.40, 0.07),
        "knee.L": (0.075, 0.13, 0.26, 0.04),
        "hock.L": (0.07, 0.24, 0.12, 0.026),
        "rear_paw.L": (0.07, 0.21, 0.025, 0.028, 0.022),
    },
    [
        ("tail_tip", "tail_mid"), ("tail_mid", "tail_base"), ("tail_base", "hips"), ("hips", "waist"),
        ("waist", "ribs"), ("ribs", "chest"), ("chest", "neck_base"), ("neck_base", "neck"),
        ("neck", "skull"), ("skull", "brow"), ("brow", "muzzle"), ("muzzle", "nose"), ("brow", "jaw"),
        ("skull", "ear_base.L"), ("ear_base.L", "ear_tip.L"),
        ("chest", "shoulder.L"), ("shoulder.L", "elbow.L"), ("elbow.L", "wrist.L"), ("wrist.L", "paw.L"),
        ("hips", "hip.L"), ("hip.L", "knee.L"), ("knee.L", "hock.L"), ("hock.L", "rear_paw.L"),
    ],
)

CAT = animal(
    {
        "tail_tip": (0, 0.50, 0.36, 0.014),
        "tail_2": (0, 0.45, 0.25, 0.016),
        "tail_1": (0, 0.35, 0.19, 0.017),
        "tail_base": (0, 0.24, 0.23, 0.02),
        "hips": (0, 0.17, 0.23, 0.05, 0.055),
        "waist": (0, 0.05, 0.225, 0.045, 0.05),
        "ribs": (0, -0.06, 0.215, 0.05, 0.06),
        "chest": (0, -0.14, 0.21, 0.048, 0.06),
        "neck_base": (0, -0.19, 0.25, 0.04),
        "neck": (0, -0.22, 0.29, 0.035),
        "skull": (0, -0.24, 0.32, 0.05),
        "face": (0, -0.285, 0.31, 0.042, 0.038),
        "muzzle": (0, -0.315, 0.30, 0.022, 0.019),
        "chin": (0, -0.295, 0.283, 0.02),
        "ear_base.L": (0.028, -0.235, 0.36, 0.02, 0.011),
        "ear_tip.L": (0.04, -0.235, 0.405, 0.008, 0.007),
        "shoulder.L": (0.04, -0.13, 0.19, 0.03),
        "elbow.L": (0.04, -0.12, 0.12, 0.018),
        "wrist.L": (0.04, -0.13, 0.03, 0.013),
        "paw.L": (0.04, -0.145, 0.012, 0.015, 0.012),
        "hip.L": (0.045, 0.16, 0.20, 0.038),
        "knee.L": (0.05, 0.11, 0.12, 0.022),
        "hock.L": (0.047, 0.19, 0.06, 0.013),
        "rear_paw.L": (0.047, 0.165, 0.012, 0.015, 0.012),
    },
    [
        ("tail_tip", "tail_2"), ("tail_2", "tail_1"), ("tail_1", "tail_base"), ("tail_base", "hips"),
        ("hips", "waist"), ("waist", "ribs"), ("ribs", "chest"), ("chest", "neck_base"),
        ("neck_base", "neck"), ("neck", "skull"), ("skull", "face"), ("face", "muzzle"), ("face", "chin"),
        ("skull", "ear_base.L"), ("ear_base.L", "ear_tip.L"),
        ("chest", "shoulder.L"), ("shoulder.L", "elbow.L"), ("elbow.L", "wrist.L"), ("wrist.L", "paw.L"),
        ("hips", "hip.L"), ("hip.L", "knee.L"), ("knee.L", "hock.L"), ("hock.L", "rear_paw.L"),
    ],
)

HORSE = animal(
    {
        "tail_tip": (0, 0.90, 0.70, 0.06, 0.04),
        "tail_mid": (0, 0.88, 1.05, 0.08, 0.06),
        "tail_base": (0, 0.78, 1.40, 0.07),
        "hips": (0, 0.55, 1.38, 0.25, 0.25),
        "loin": (0, 0.25, 1.36, 0.25, 0.26),
        "barrel": (0, -0.10, 1.28, 0.28, 0.33),
        "chest": (0, -0.42, 1.28, 0.24, 0.32),
        "neck_base": (0, -0.62, 1.50, 0.17, 0.22),
        "neck": (0, -0.80, 1.78, 0.12, 0.16),
        "poll": (0, -0.92, 2.02, 0.10),
        "forehead": (0, -1.02, 1.96, 0.105),
        "jaw": (0, -0.97, 1.86, 0.09, 0.12),
        "nose_bridge": (0, -1.14, 1.78, 0.08, 0.085),
        "muzzle": (0, -1.26, 1.64, 0.08),
        "ear_base.L": (0.055, -0.92, 2.08, 0.035, 0.025),
        "ear_tip.L": (0.075, -0.90, 2.20, 0.016, 0.013),
        "shoulder.L": (0.16, -0.42, 1.18, 0.12),
        "elbow.L": (0.16, -0.38, 0.94, 0.085),
        "knee.L": (0.155, -0.40, 0.52, 0.055),
        "fetlock.L": (0.155, -0.40, 0.20, 0.045),
        "hoof.L": (0.155, -0.44, 0.05, 0.06, 0.055),
        "hip.L": (0.17, 0.52, 1.22, 0.16),
        "stifle.L": (0.19, 0.38, 0.90, 0.11),
        "hock.L": (0.16, 0.62, 0.55, 0.065),
        "rear_fetlock.L": (0.16, 0.58, 0.20, 0.045),
        "rear_hoof.L": (0.16, 0.55, 0.05, 0.06, 0.055),
    },
    [
        ("tail_tip", "tail_mid"), ("tail_mid", "tail_base"), ("tail_base", "hips"), ("hips", "loin"),
        ("loin", "barrel"), ("barrel", "chest"), ("chest", "neck_base"), ("neck_base", "neck"),
        ("neck", "poll"), ("poll", "forehead"), ("poll", "jaw"), ("forehead", "nose_bridge"),
        ("nose_bridge", "muzzle"), ("poll", "ear_base.L"), ("ear_base.L", "ear_tip.L"),
        ("chest", "shoulder.L"), ("shoulder.L", "elbow.L"), ("elbow.L", "knee.L"), ("knee.L", "fetlock.L"),
        ("fetlock.L", "hoof.L"),
        ("hips", "hip.L"), ("hip.L", "stifle.L"), ("stifle.L", "hock.L"), ("hock.L", "rear_fetlock.L"),
        ("rear_fetlock.L", "rear_hoof.L"),
    ],
)

COW = animal(
    {
        "tail_tip": (0, 0.86, 0.45, 0.05),
        "tail_mid": (0, 0.85, 0.85, 0.035),
        "tail_base": (0, 0.80, 1.30, 0.06),
        "hips": (0, 0.60, 1.18, 0.30, 0.24),
        "loin": (0, 0.25, 1.10, 0.33, 0.32),
        "barrel": (0, -0.10, 1.02, 0.38, 0.40),
        "chest": (0, -0.42, 1.02, 0.30, 0.38),
        "neck_base": (0, -0.62, 1.12, 0.22, 0.28),
        "neck": (0, -0.78, 1.20, 0.17, 0.24),
        "poll": (0, -0.90, 1.30, 0.15),
        "forehead": (0, -0.98, 1.20, 0.15, 0.12),
        "muzzle": (0, -1.10, 0.98, 0.11, 0.09),
        "nose": (0, -1.14, 0.92, 0.12, 0.08),
        "horn_base.L": (0.12, -0.91, 1.38, 0.04),
        "horn_tip.L": (0.24, -0.88, 1.46, 0.03),
        "ear_base.L": (0.14, -0.93, 1.30, 0.04, 0.06),
        "ear_tip.L": (0.27, -0.92, 1.25, 0.035, 0.06),
        "shoulder.L": (0.20, -0.42, 0.92, 0.14),
        "elbow.L": (0.20, -0.38, 0.66, 0.09),
        "knee.L": (0.19, -0.40, 0.36, 0.065),
        "fetlock.L": (0.19, -0.40, 0.14, 0.055),
        "hoof.L": (0.19, -0.44, 0.04, 0.07, 0.065),
        "hip.L": (0.21, 0.58, 1.05, 0.18),
        "stifle.L": (0.22, 0.42, 0.70, 0.12),
        "hock.L": (0.19, 0.66, 0.42, 0.07),
        "rear_fetlock.L": (0.19, 0.62, 0.14, 0.055),
        "rear_hoof.L": (0.19, 0.60, 0.04, 0.07, 0.065),
    },
    [
        ("tail_tip", "tail_mid"), ("tail_mid", "tail_base"), ("tail_base", "hips"), ("hips", "loin"),
        ("loin", "barrel"), ("barrel", "chest"), ("chest", "neck_base"), ("neck_base", "neck"),
        ("neck", "poll"), ("poll", "forehead"), ("forehead", "muzzle"), ("muzzle", "nose"),
        ("poll", "horn_base.L"), ("horn_base.L", "horn_tip.L"), ("poll", "ear_base.L"),
        ("ear_base.L", "ear_tip.L"),
        ("chest", "shoulder.L"), ("shoulder.L", "elbow.L"), ("elbow.L", "knee.L"), ("knee.L", "fetlock.L"),
        ("fetlock.L", "hoof.L"),
        ("hips", "hip.L"), ("hip.L", "stifle.L"), ("stifle.L", "hock.L"), ("hock.L", "rear_fetlock.L"),
        ("rear_fetlock.L", "rear_hoof.L"),
    ],
)

PIG = animal(
    {
        "tail_tip": (0, 0.50, 0.55, 0.016),
        "tail_base": (0, 0.45, 0.62, 0.025),
        "rump": (0, 0.35, 0.55, 0.20, 0.20),
        "loin": (0, 0.12, 0.55, 0.22, 0.23),
        "barrel": (0, -0.12, 0.52, 0.23, 0.25),
        "chest": (0, -0.32, 0.52, 0.20, 0.23),
        "neck": (0, -0.45, 0.56, 0.17, 0.19),
        "head": (0, -0.56, 0.58, 0.135),
        "snout_base": (0, -0.68, 0.54, 0.08, 0.075),
        "snout": (0, -0.78, 0.52, 0.065),
        "ear_base.L": (0.065, -0.55, 0.70, 0.045, 0.025),
        "ear_tip.L": (0.11, -0.63, 0.74, 0.035, 0.018),
        "shoulder.L": (0.12, -0.30, 0.40, 0.09),
        "elbow.L": (0.12, -0.30, 0.25, 0.055),
        "wrist.L": (0.12, -0.31, 0.09, 0.04),
        "hoof.L": (0.12, -0.33, 0.03, 0.045, 0.04),
        "hip.L": (0.12, 0.32, 0.42, 0.11),
        "stifle.L": (0.13, 0.27, 0.26, 0.07),
        "hock.L": (0.12, 0.36, 0.12, 0.04),
        "rear_hoof.L": (0.12, 0.34, 0.03, 0.045, 0.04),
    },
    [
        ("tail_tip", "tail_base"), ("tail_base", "rump"), ("rump", "loin"), ("loin", "barrel"),
        ("barrel", "chest"), ("chest", "neck"), ("neck", "head"), ("head", "snout_base"),
        ("snout_base", "snout"), ("head", "ear_base.L"), ("ear_base.L", "ear_tip.L"),
        ("chest", "shoulder.L"), ("shoulder.L", "elbow.L"), ("elbow.L", "wrist.L"), ("wrist.L", "hoof.L"),
        ("rump", "hip.L"), ("hip.L", "stifle.L"), ("stifle.L", "hock.L"), ("hock.L", "rear_hoof.L"),
    ],
)

BEAR = animal(
    {
        "tail": (0, 0.80, 0.88, 0.05),
        "rump": (0, 0.62, 0.85, 0.28, 0.30),
        "loin": (0, 0.30, 0.88, 0.30, 0.32),
        "barrel": (0, -0.05, 0.88, 0.33, 0.36),
        "chest": (0, -0.38, 0.90, 0.30, 0.36),
        "hump": (0, -0.35, 1.08, 0.18),
        "neck": (0, -0.62, 0.92, 0.22, 0.24),
        "head": (0, -0.80, 0.92, 0.17),
        "muzzle": (0, -0.98, 0.86, 0.09, 0.085),
        "nose": (0, -1.06, 0.85, 0.06),
        "ear_base.L": (0.11, -0.78, 1.06, 0.04, 0.03),
        "ear_tip.L": (0.13, -0.78, 1.11, 0.035, 0.025),
        "shoulder.L": (0.22, -0.40, 0.70, 0.16),
        "elbow.L": (0.22, -0.38, 0.45, 0.12),
        "wrist.L": (0.22, -0.40, 0.12, 0.09),
        "paw.L": (0.22, -0.47, 0.05, 0.10, 0.06),
        "hip.L": (0.22, 0.58, 0.72, 0.20),
        "knee.L": (0.23, 0.45, 0.45, 0.13),
        "ankle.L": (0.22, 0.60, 0.14, 0.09),
        "rear_paw.L": (0.22, 0.48, 0.05, 0.10, 0.06),
    },
    [
        ("tail", "rump"), ("rump", "loin"), ("loin", "barrel"), ("barrel", "chest"), ("chest", "hump"),
        ("chest", "neck"), ("neck", "head"), ("head", "muzzle"), ("muzzle", "nose"),
        ("head", "ear_base.L"), ("ear_base.L", "ear_tip.L"),
        ("chest", "shoulder.L"), ("shoulder.L", "elbow.L"), ("elbow.L", "wrist.L"), ("wrist.L", "paw.L"),
        ("rump", "hip.L"), ("hip.L", "knee.L"), ("knee.L", "ankle.L"), ("ankle.L", "rear_paw.L"),
    ],
)

# Crouched, as a rabbit usually sits.
RABBIT = animal(
    {
        "tail": (0, 0.21, 0.13, 0.03),
        "rump": (0, 0.12, 0.13, 0.09, 0.10),
        "belly": (0, 0.02, 0.13, 0.085, 0.09),
        "chest": (0, -0.08, 0.14, 0.07, 0.08),
        "neck": (0, -0.12, 0.19, 0.05),
        "head": (0, -0.15, 0.23, 0.05, 0.048),
        "muzzle": (0, -0.20, 0.21, 0.03, 0.028),
        "ear_base.L": (0.032, -0.13, 0.28, 0.018, 0.012),
        "ear_mid.L": (0.042, -0.11, 0.36, 0.024, 0.012),
        "ear_tip.L": (0.046, -0.10, 0.42, 0.014, 0.011),
        "haunch.L": (0.06, 0.08, 0.10, 0.06),
        "heel.L": (0.06, 0.12, 0.02, 0.02),
        "toe.L": (0.06, 0.0, 0.015, 0.022, 0.015),
        "shoulder.L": (0.035, -0.08, 0.10, 0.025),
        "wrist.L": (0.035, -0.10, 0.02, 0.015),
        "paw.L": (0.035, -0.12, 0.012, 0.016, 0.012),
    },
    [
        ("tail", "rump"), ("rump", "belly"), ("belly", "chest"), ("chest", "neck"), ("neck", "head"),
        ("head", "muzzle"), ("head", "ear_base.L"), ("ear_base.L", "ear_mid.L"), ("ear_mid.L", "ear_tip.L"),
        ("rump", "haunch.L"), ("haunch.L", "heel.L"), ("heel.L", "toe.L"),
        ("chest", "shoulder.L"), ("shoulder.L", "wrist.L"), ("wrist.L", "paw.L"),
    ],
)

# Standing, wings folded against the body.
BIRD = animal(
    {
        "tail_tip": (0, 0.22, 0.08, 0.045, 0.01),
        "tail_base": (0, 0.10, 0.14, 0.03, 0.02),
        "rump": (0, 0.06, 0.17, 0.05),
        "belly": (0, 0.0, 0.19, 0.065, 0.07),
        "breast": (0, -0.05, 0.22, 0.06, 0.065),
        "neck": (0, -0.07, 0.28, 0.04),
        "head": (0, -0.08, 0.32, 0.045),
        "beak_base": (0, -0.12, 0.315, 0.018, 0.016),
        "beak_tip": (0, -0.16, 0.30, 0.008),
        "wing_root.L": (0.055, -0.04, 0.24, 0.014, 0.035),
        "wing_mid.L": (0.06, 0.05, 0.21, 0.013, 0.03),
        "wing_tip.L": (0.04, 0.15, 0.16, 0.011, 0.015),
        "thigh.L": (0.03, 0.01, 0.13, 0.025),
        "shin.L": (0.03, 0.0, 0.06, 0.011),
        "foot.L": (0.03, -0.01, 0.015, 0.011),
        "toe_front.L": (0.03, -0.05, 0.009, 0.008),
        "toe_back.L": (0.03, 0.025, 0.009, 0.008),
    },
    [
        ("tail_tip", "tail_base"), ("tail_base", "rump"), ("rump", "belly"), ("belly", "breast"),
        ("breast", "neck"), ("neck", "head"), ("head", "beak_base"), ("beak_base", "beak_tip"),
        ("wing_root.L", "wing_mid.L"), ("wing_mid.L", "wing_tip.L"),
        ("thigh.L", "shin.L"), ("shin.L", "foot.L"), ("foot.L", "toe_front.L"), ("foot.L", "toe_back.L"),
    ],
)

# Flattened side to side; the fins grow out of the body, thick enough to carve.
FISH = animal(
    {
        "snout": (0, -0.30, 0.0, 0.03, 0.035),
        "head": (0, -0.22, 0.0, 0.06, 0.09),
        "body": (0, -0.08, 0.0, 0.07, 0.12),
        "body_back": (0, 0.08, 0.0, 0.055, 0.09),
        "peduncle": (0, 0.22, 0.0, 0.025, 0.035),
        "fin_base": (0, 0.26, 0.0, 0.012, 0.04),
        "fin_top": (0, 0.36, 0.09, 0.01, 0.03),
        "fin_bottom": (0, 0.36, -0.09, 0.01, 0.03),
        "dorsal_root": (0, -0.06, 0.08, 0.012, 0.04),
        "dorsal_tip": (0, 0.03, 0.17, 0.01, 0.02),
        "pectoral_root.L": (0.04, -0.16, -0.04, 0.012, 0.02),
        "pectoral_tip.L": (0.09, -0.10, -0.07, 0.01, 0.025),
    },
    [
        ("snout", "head"), ("head", "body"), ("body", "body_back"), ("body_back", "peduncle"),
        ("peduncle", "fin_base"), ("fin_base", "fin_top"), ("fin_base", "fin_bottom"),
        ("dorsal_root", "dorsal_tip"), ("pectoral_root.L", "pectoral_tip.L"),
    ],
)

# Name on the command line: (menu and file name, the quads QuadriFlow aims for, skeleton).
ANIMALS = {
    "dog": ("Dog", 4000, DOG),
    "cat": ("Cat", 4000, CAT),
    "horse": ("Horse", 6000, HORSE),
    "cow": ("Cow", 8000, COW),
    "pig": ("Pig", 5000, PIG),
    "bear": ("Bear", 6000, BEAR),
    "rabbit": ("Rabbit", 8000, RABBIT),
    "bird": ("Bird", 8000, BIRD),
    "fish": ("Fish", 4000, FISH),
}


def mirrored(points, edges):
    points = dict(points)
    for name, value in list(points.items()):
        if name.endswith(".L"):
            points[name[:-2] + ".R"] = (-value[0],) + tuple(value[1:])
    out = []
    for a, b in edges:
        out.append((a, b))
        if a.endswith(".L") or b.endswith(".L"):
            out.append((a.replace(".L", ".R"), b.replace(".L", ".R")))
    return points, out


def run(operator, obj, **kwargs):
    with bpy.context.temp_override(object=obj, active_object=obj, selected_objects=[obj],
                                   selected_editable_objects=[obj]):
        return operator(**kwargs)


def spheres(points, edges):
    """Spheres along every edge, close enough to read as one tapered tube. An oval
    cross-section is a row of spheres of the short radius across its long axis: x across the
    body, and the other axis square to the edge and to x (y for an edge that runs along x,
    such as an ear standing out sideways)."""
    out = []
    for a, b in edges:
        pa, pb = Vector(points[a][:3]), Vector(points[b][:3])
        ra = (points[a][3], points[a][-1])
        rb = (points[b][3], points[b][-1])
        along = pb - pa
        other = along.cross(Vector((1, 0, 0)))
        other = other.normalized() if other.length > 0.3 * along.length else Vector((0, 1, 0))
        steps = max(2, math.ceil(along.length / (min(ra + rb) / 3)))
        for i in range(steps + 1):
            t = i / steps
            centre = pa.lerp(pb, t)
            rx = ra[0] + (rb[0] - ra[0]) * t
            ry = ra[1] + (rb[1] - ra[1]) * t
            short, axis = (ry, Vector((1, 0, 0))) if rx > ry else (rx, other)
            spread = abs(rx - ry)
            count = 1 + math.ceil(2 * spread / (short / 3)) if spread > 1e-6 else 1
            for k in range(count):
                offset = 0.0 if count == 1 else -spread + 2 * spread * k / (count - 1)
                out.append((centre + axis * offset, short))
    return out


def sdf_surface(name, balls, voxel):
    """One closed surface around the spheres: their union as a signed-distance grid, the
    creases where they meet filled in (SDF Grid Fillet), then meshed."""
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata([tuple(c) for c, _ in balls], [], [])
    radius = mesh.attributes.new("radius", "FLOAT", "POINT")
    radius.data.foreach_set("value", [r for _, r in balls])
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.scene.collection.objects.link(obj)
    tree = bpy.data.node_groups.new(name, "GeometryNodeTree")
    tree.interface.new_socket("Geometry", in_out="INPUT", socket_type="NodeSocketGeometry")
    tree.interface.new_socket("Geometry", in_out="OUTPUT", socket_type="NodeSocketGeometry")
    nodes, links = tree.nodes, tree.links
    group_in = nodes.new("NodeGroupInput")
    group_out = nodes.new("NodeGroupOutput")
    to_points = nodes.new("GeometryNodeMeshToPoints")
    attribute = nodes.new("GeometryNodeInputNamedAttribute")
    attribute.data_type = "FLOAT"
    attribute.inputs["Name"].default_value = "radius"
    to_grid = nodes.new("GeometryNodePointsToSDFGrid")
    to_grid.inputs["Voxel Size"].default_value = voxel
    fillet = nodes.new("GeometryNodeSDFGridFillet")
    fillet.inputs["Iterations"].default_value = FILLET_ITERATIONS
    mean = nodes.new("GeometryNodeSDFGridMean")
    mean.inputs["Width"].default_value = 1
    mean.inputs["Iterations"].default_value = 2
    to_mesh = nodes.new("GeometryNodeGridToMesh")
    links.new(group_in.outputs[0], to_points.inputs["Mesh"])
    links.new(attribute.outputs["Attribute"], to_points.inputs["Radius"])
    links.new(to_points.outputs["Points"], to_grid.inputs["Points"])
    links.new(attribute.outputs["Attribute"], to_grid.inputs["Radius"])
    links.new(to_grid.outputs["SDF Grid"], fillet.inputs["Grid"])
    links.new(fillet.outputs["Grid"], mean.inputs["Grid"])
    links.new(mean.outputs["Grid"], to_mesh.inputs["Grid"])
    links.new(to_mesh.outputs["Mesh"], group_out.inputs[0])
    modifier = obj.modifiers.new("surface", "NODES")
    modifier.node_group = tree
    run(bpy.ops.object.modifier_apply, obj, modifier="surface")
    return obj


def build(label, target, spec):
    points, edges = mirrored(*spec)
    balls = spheres(points, edges)
    low = Vector([min(c[i] - r for c, r in balls) for i in range(3)])
    high = Vector([max(c[i] + r for c, r in balls) for i in range(3)])
    size = max(high - low)
    dense = sdf_surface(label + " surface", balls, size / VOXELS)
    smooth = dense.modifiers.new("smooth", "SMOOTH")
    smooth.factor = 0.5
    smooth.iterations = 4
    run(bpy.ops.object.modifier_apply, dense, modifier="smooth")
    dense.data.use_mirror_x = True  # QuadriFlow's use_mesh_symmetry follows the mesh's mirror axes
    # QuadriFlow's result depends on its seed; now and then one leaves a fault the checks
    # below catch, and the next seed does not.
    for seed in range(SEEDS):
        obj = bpy.data.objects.new(label, dense.data.copy())
        bpy.context.scene.collection.objects.link(obj)
        run(bpy.ops.object.quadriflow_remesh, obj, use_mesh_symmetry=True, use_preserve_sharp=False,
            use_preserve_boundary=False, smooth_normals=False, mode="FACES", target_faces=target, seed=seed)
        weld_mirror_seam(obj, size * 1e-6)
        untangle(obj)
        relax = obj.modifiers.new("relax", "SMOOTH")
        relax.factor = 0.3
        relax.iterations = 2
        run(bpy.ops.object.modifier_apply, obj, modifier="relax")
        problems = check(obj)
        if not 0.5 * target <= len(obj.data.polygons) <= 1.5 * target:
            problems.append(f"{len(obj.data.polygons)} faces for a target of {target} (QuadriFlow failed)")
        if not problems:
            break
        print(f"{label}, seed {seed}: " + "; ".join(problems))
        bpy.data.objects.remove(obj)
    else:
        raise SystemExit(f"{label}: no seed of {SEEDS} gave a clean mesh")
    bpy.data.objects.remove(dense)
    obj.name = label
    bpy.context.view_layer.objects.active = obj  # edit mode works on the view layer's active object
    # UVs.
    with bpy.context.temp_override(object=obj, active_object=obj, selected_objects=[obj],
                                   selected_editable_objects=[obj]):
        bpy.ops.object.mode_set(mode="EDIT")
        bpy.ops.mesh.select_all(action="SELECT")
        bpy.ops.uv.smart_project(angle_limit=math.radians(66.0), island_margin=0.01, scale_to_bounds=False)
        bpy.ops.object.mode_set(mode="OBJECT")
    return obj


def weld_mirror_seam(obj, distance):
    """QuadriFlow builds one half and mirrors it, leaving the halves apart along x = 0, and now
    and then a quad lying in the plane itself, which the mirror doubles. Drop those quads, put
    the open edges' vertices on the plane, where each meets its mirror twin, and merge them."""
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    flat = [f for f in mesh.faces if all(abs(v.co.x) < distance for v in f.verts)]
    bmesh.ops.delete(mesh, geom=flat, context="FACES_ONLY")
    bmesh.ops.delete(mesh, geom=[e for e in mesh.edges if e.is_wire], context="EDGES")
    bmesh.ops.delete(mesh, geom=[v for v in mesh.verts if not v.link_edges], context="VERTS")
    seam = [v for v in mesh.verts if any(e.is_boundary for e in v.link_edges)]
    for v in seam:
        v.co.x = 0.0
    bmesh.ops.remove_doubles(mesh, verts=seam, dist=distance)
    # A quad with three corners on the plane meets its twin along two edges, leaving the middle
    # corner on two edges only: dissolving it makes the pair one quad across the seam.
    bmesh.ops.dissolve_verts(mesh, verts=[v for v in mesh.verts if len(v.link_edges) == 2])
    # A triangle with two corners on the plane meets its twin along the seam: join the pair.
    bmesh.ops.join_triangles(mesh, faces=[f for f in mesh.faces if len(f.verts) == 3],
                             angle_face_threshold=math.pi, angle_shape_threshold=math.pi)
    # Even out the quads those repairs leave along the seam. Each seam vertex's neighbours
    # come in mirror pairs, so averaging keeps it on the plane.
    region = {v for v in mesh.verts if abs(v.co.x) < distance}
    region |= {e.other_vert(v) for v in region for e in v.link_edges}
    for _ in range(4):
        moved = {v: v.co.lerp(sum((e.other_vert(v).co for e in v.link_edges), Vector()) / len(v.link_edges), 0.5)
                 for v in region}
        for v, co in moved.items():
            v.co = co
    mesh.to_mesh(obj.data)
    mesh.free()


def folded_edges(mesh):
    return [e for e in mesh.edges if e.is_manifold and e.link_faces[0].normal.dot(e.link_faces[1].normal) < -0.5]


def untangle(obj):
    """QuadriFlow can fold a few quads over in a tight groove (where a thigh meets the belly):
    relax each fold and the two rings of vertices around it until none is left."""
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    for _ in range(10):
        folds = folded_edges(mesh)
        if not folds:
            break
        region = {v for e in folds for v in e.verts}
        for _ in range(2):
            region |= {n for v in region for e in v.link_edges for n in e.verts}
        for _ in range(8):
            moved = {v: sum((e.other_vert(v).co for e in v.link_edges), Vector()) / len(v.link_edges)
                     for v in region}
            for v, co in moved.items():
                v.co = co
        mesh.normal_update()
    mesh.to_mesh(obj.data)
    mesh.free()


def check(obj):
    """What keeps it from being a sculpting base: anything but one closed, all-quad piece
    shaped like a sphere, with no folded edges."""
    mesh = bmesh.new()
    mesh.from_mesh(obj.data)
    problems = []
    if any(len(f.verts) != 4 for f in mesh.faces):
        problems.append("faces that are not quads")
    if any(not e.is_manifold for e in mesh.edges):
        problems.append("open or non-manifold edges")
    euler = len(mesh.verts) - len(mesh.edges) + len(mesh.faces)
    if euler != 2:
        problems.append(f"Euler characteristic {euler}, not 2 (holes, handles or loose pieces)")
    folded = len(folded_edges(mesh))
    if folded:
        problems.append(f"{folded} folded edges")
    mesh.free()
    return problems


def export(obj, folder):
    for other in bpy.context.view_layer.objects:
        other.select_set(other is obj)
    bpy.context.view_layer.objects.active = obj
    path = folder / f"{obj.name}.obj"
    bpy.ops.wm.obj_export(filepath=str(path), export_selected_objects=True, apply_modifiers=False,
                          export_uv=True, export_normals=False, export_materials=False,
                          export_triangulated_mesh=False, forward_axis="NEGATIVE_Z", up_axis="Y")
    polygons = obj.data.polygons
    quads = sum(1 for p in polygons if p.loop_total == 4)
    print(f"BUILT {path}: {len(obj.data.vertices)} vertices, {len(polygons)} faces, {quads} quads, "
          f"size {tuple(round(d, 3) for d in obj.dimensions)}")


def main():
    args = sys.argv[sys.argv.index("--") + 1:]
    folder = pathlib.Path(args[0]).resolve()
    only = set(args[1:])
    bpy.ops.wm.read_factory_settings(use_empty=True)
    for name, (label, target, spec) in ANIMALS.items():
        if only and name not in only:
            continue
        export(build(label, target, spec), folder)


main()
