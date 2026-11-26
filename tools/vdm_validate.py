#!/usr/bin/env python3
"""Vector displacement and normal map validation in real renderers (PRD M4 must;
MUDBOX_PARITY §6; ADR-017).

    python tools/vdm_validate.py [--build build/windows-msvc-release] [--assets DIR]

1. Writes the validation assets with cumadh_vdm_assets (tests/bake/vdm_assets_main.cpp):
   low.obj (the target), high.obj (the sculpted reference), vdm.1001.exr (absolute
   tangent VDM), normal.1001.exr (tangent space normal map), all 32-bit float EXR tiles
   of "<UDIM>" sets written through io/image, and assets.json (levels, size, cage, and
   the in-house reference applier's result, which follows Cycles' formula).
2. Blender (Cycles), if installed: tools/vdm_blender.py displaces low.obj with the VDM
   (Subdivision Surface + Vector Displacement node, tangent space) and measures the
   rendered surface against high.obj; then bakes a reference normal map (selected to
   active) and compares it with normal.1001.exr in 8-bit steps.
3. Arnold, if installed (kick, from MtoA or the SDK): renders low.obj subdivided
   (catclark) and displaced through vector_map (tangent space, order XZY) reading
   vdm.<udim>.exr (Arnold's UDIM token), the P and Z AOVs from the same 14 views, and
   Blender measures them against high.obj.
Must: the displaced surface's largest distance to high.obj under 0.5 % of high.obj's
bounding-box diagonal, in each renderer found; a check whose renderer is missing is
PENDING, with what to install.

Search order for the applications: PATH, then the usual install folders on every drive
(Program Files, Program Files (x86), Steam, %LOCALAPPDATA%\\Programs, and the drive root).
"""

import argparse
import glob
import json
import os
import shutil
import string
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOLERANCE_PERCENT = 0.5
# The tangent-space normal map against Blender's bake of the same surfaces, in 8-bit steps
# over the interior texels (seams excluded). Pre-registered by the M4 review (F7) as a
# PROPOSED threshold for the user to confirm (docs/STATUS.md): at least 99.9 % within 1 LSB
# and none more than 4 LSB. Measured before it was set: 99.983 % and 4 LSB.
NORMAL_WITHIN_1_LSB_PERCENT = 99.9
NORMAL_MAX_LSB = 4
VIEWS = [(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)] + [
    (x, y, z) for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)
]
RESOLUTION = 384
HALF_WINDOW = 1.4  # the orthographic half width (vdm_blender.py ORTHO_SCALE / 2)
WATERMARK_SHIFTS = (-0.9, 0.0, 0.9)


def drives():
    if os.name != "nt":
        return ["/"]
    return [f"{d}:\\" for d in string.ascii_uppercase if os.path.exists(f"{d}:\\")]


def find_application(executable, patterns):
    """PATH first, then `patterns` (globs relative to each install root)."""
    on_path = shutil.which(executable)
    if on_path:
        return on_path
    roots = []
    for drive in drives():
        roots += [os.path.join(drive, "Program Files"), os.path.join(drive, "Program Files (x86)"),
                  os.path.join(drive, "Program Files (x86)", "Steam", "steamapps", "common"),
                  os.path.join(drive, "SteamLibrary", "steamapps", "common"), drive]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        roots.append(os.path.join(local, "Programs"))
    for root in roots:
        for pattern in patterns:
            found = sorted(glob.glob(os.path.join(root, pattern)))
            if found:
                return found[-1]  # the highest version
    return None


def find_blender():
    return find_application("blender", ["Blender Foundation/Blender*/blender.exe", "Blender/blender.exe",
                                        "Blender*/blender.exe"])


def find_kick():
    return find_application("kick", ["Autodesk/Arnold/Maya*/bin/kick.exe", "Autodesk/Arnold*/bin/kick.exe",
                                     "Arnold*/bin/kick.exe"])


def find_mayapy():
    return find_application("mayapy", ["Autodesk/Maya*/bin/mayapy.exe"])


def find_generator(build):
    name = "cumadh_vdm_assets.exe" if os.name == "nt" else "cumadh_vdm_assets"
    candidates = []
    if build:
        candidates += glob.glob(os.path.join(build, "tests", "**", name), recursive=True)
    candidates += glob.glob(os.path.join(REPO, "build", "*", "tests", "**", name), recursive=True)
    candidates = [c for c in candidates if os.path.isfile(c)]
    return max(candidates, key=os.path.getmtime) if candidates else None


def read_obj(path):
    positions, uvs, faces = [], [], []
    with open(path) as f:
        for line in f:
            parts = line.split()
            if not parts:
                continue
            if parts[0] == "v":
                positions.append(tuple(float(x) for x in parts[1:4]))
            elif parts[0] == "vt":
                uvs.append(tuple(float(x) for x in parts[1:3]))
            elif parts[0] == "f":
                faces.append([tuple(int(i) - 1 for i in corner.split("/")[:2]) for corner in parts[1:]])
    return positions, uvs, faces


def arnold_scene(folder, assets, view, shift, index, tag, scale):
    positions, uvs, faces = read_obj(os.path.join(folder, "low.obj"))
    norm = sum(c * c for c in view) ** 0.5
    eye = [6.0 * c / norm for c in view]
    up = (0, 0, 1) if abs(view[2]) < 0.99 * norm else (0, 1, 0)
    flat = lambda values: " ".join(str(v) for v in values)
    exr = os.path.join(folder, f"{tag}_view{index}.exr").replace("\\", "/")
    vdm = os.path.join(folder, "vdm.<udim>.exr").replace("\\", "/")  # Arnold's UDIM token
    return f"""options
{{
 AA_samples 1
 xres {RESOLUTION}
 yres {RESOLUTION}
 camera "camera"
 outputs 2 1 STRING "P VECTOR closest exr" "Z FLOAT closest exr"
 texture_auto_generate_tx off
 texture_use_existing_tx off
 skip_license_check on
 abort_on_license_fail off
}}
closest_filter {{ name closest }}
driver_exr {{ name exr filename "{exr}" half_precision off }}
ortho_camera
{{
 name camera
 position {flat(eye)}
 look_at 0 0 0
 up {flat(up)}
 screen_window_min -{HALF_WINDOW} {shift - HALF_WINDOW}
 screen_window_max {HALF_WINDOW} {shift + HALF_WINDOW}
}}
image
{{
 name vdm_texture
 filename "{vdm}"
 filter bilinear
 swrap clamp
 twrap clamp
 color_space "Raw"
}}
vector_map
{{
 name vdm_vector
 input vdm_texture
 order "XZY"
 color_to_signed off
 tangent_space on
 scale {scale}
}}
polymesh
{{
 name low
 nsides {len(faces)} 1 UINT {flat(len(f) for f in faces)}
 vidxs {sum(len(f) for f in faces)} 1 UINT {flat(c[0] for f in faces for c in f)}
 vlist {len(positions)} 1 VECTOR {flat(x for p in positions for x in p)}
 uvidxs {sum(len(f) for f in faces)} 1 UINT {flat(c[1] for f in faces for c in f)}
 uvlist {len(uvs)} 1 VECTOR2 {flat(x for t in uvs for x in t)}
 smoothing on
 subdiv_type "catclark"
 subdiv_iterations {assets["levels"]}
 subdiv_adaptive_error 0
 subdiv_uv_smoothing "pin_corners"
 disp_map vdm_vector
 disp_padding 0.3
 disp_height 1
 disp_zero_value 0
 disp_autobump off
}}
"""


def run_blender(blender, folder, mode, log):
    command = [blender, "-b", "--factory-startup", "--python", os.path.join(REPO, "tools", "vdm_blender.py"), "--",
               "--assets", folder, "--mode", mode]
    with open(os.path.join(folder, f"blender_{mode}.log"), "w") as out:
        subprocess.run(command, stdout=out, stderr=subprocess.STDOUT, check=False, timeout=3600)
    path = os.path.join(folder, f"{mode}_result.json")
    if not os.path.exists(path):
        log(f"  Blender {mode} failed; see blender_{mode}.log")
        return None
    with open(path) as f:
        return json.load(f)


def run_arnold(kick, blender, folder, assets, log):
    # Arnold without a licence draws a watermark across the middle rows of every AOV
    # (vdm_blender.py leaves those rows out), so each view is also rendered with the
    # object moved up and down the frame: every part of it is seen outside the band.
    for tag, scale in (("arnold", 1.0), ("arnold_bare", 0.0)):
        index = 0
        for view in VIEWS:
            for shift in WATERMARK_SHIFTS:
                scene = os.path.join(folder, f"{tag}_view{index}.ass")
                with open(scene, "w") as f:
                    f.write(arnold_scene(folder, assets, view, shift, index, tag, scale))
                with open(os.path.join(folder, "arnold.log"), "a") as out:
                    subprocess.run([kick, "-i", scene, "-dw", "-dp", "-sl", "-v", "1"], stdout=out,
                                   stderr=subprocess.STDOUT, check=False, timeout=1800)
                index += 1
    return run_blender(blender, folder, "measure", log)


def normal_verdict(normal):
    if normal is None or "interior" not in normal:
        return "FAIL (no result)"
    interior = normal["interior"]
    measured = (f"{interior['within_1_lsb_percent']:.3f} % of interior texels within 1 LSB, "
                f"max {interior['max_lsb']:.0f} LSB (threshold >= {NORMAL_WITHIN_1_LSB_PERCENT} %, "
                f"<= {NORMAL_MAX_LSB} LSB, proposed)")
    passed = (interior["within_1_lsb_percent"] >= NORMAL_WITHIN_1_LSB_PERCENT
              and interior["max_lsb"] <= NORMAL_MAX_LSB)
    return ("PASS: " if passed else "FAIL: ") + measured


def verdict(result):
    if result is None or "displaced" not in result:
        return "FAIL (no result)"
    return "PASS" if result["displaced"]["max_percent"] < TOLERANCE_PERCENT else "FAIL"


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build", help="a build folder holding cumadh_vdm_assets")
    parser.add_argument("--assets", default=os.path.join(REPO, "build", "vdm_assets"))
    parser.add_argument("--levels", type=int, default=4)
    parser.add_argument("--size", type=int, default=1024)
    args = parser.parse_args()
    folder = os.path.abspath(args.assets)
    report = {}
    log = print

    generator = find_generator(args.build)
    if generator is None:
        log("cumadh_vdm_assets not found: build the project first (target cumadh_vdm_assets)")
        return 2
    subprocess.run([generator, folder, str(args.levels), str(args.size)], check=True)
    with open(os.path.join(folder, "assets.json")) as f:
        assets = json.load(f)
    report["reference_applier"] = assets["reference_applier"]
    log(f"In-house reference applier (Cycles' formula): max {assets['reference_applier']['max_percent']:.4f} %")

    blender, kick, mayapy = find_blender(), find_kick(), find_mayapy()
    report["applications"] = {"blender": blender, "kick": kick, "mayapy": mayapy}
    log(f"Blender: {blender or 'not found'}\nArnold kick: {kick or 'not found'}\nmayapy: {mayapy or 'not found'}")

    checks = {}
    if blender:
        cycles = run_blender(blender, folder, "cycles", log)
        report["cycles"] = cycles
        checks["VDM in Blender Cycles"] = verdict(cycles)
        normal = run_blender(blender, folder, "normal", log)
        report["normal"] = normal
        checks["Normal map vs Blender bake"] = normal_verdict(normal)
    else:
        checks["VDM in Blender Cycles"] = "PENDING: install Blender 4.2+ (blender.org)"
        checks["Normal map vs Blender bake"] = "PENDING: install Blender 4.2+"
    if kick and blender:
        arnold = run_arnold(kick, blender, folder, assets, log)
        report["arnold"] = arnold
        checks["VDM in Arnold"] = verdict(arnold)
    elif kick:
        checks["VDM in Arnold"] = "PENDING: Blender is needed to measure Arnold's renders"
    else:
        checks["VDM in Arnold"] = "PENDING: install Maya with MtoA, or the Arnold SDK (kick)"

    for name in ("cycles", "arnold"):
        if report.get(name) and "displaced" in report[name]:
            d, u = report[name]["displaced"], report[name].get("undisplaced", {})
            log(f"{name}: displaced max {d['max_percent']:.4f} % rms {d['rms_percent']:.4f} % of the diagonal "
                f"({d['points']} points); undisplaced max {u.get('max_percent', float('nan')):.3f} %")
    for name, value in checks.items():
        log(f"{name}: {value}")
    report["checks"] = checks
    with open(os.path.join(folder, "validation.json"), "w") as f:
        json.dump(report, f, indent=2)
    return 1 if any(v.startswith("FAIL") for v in checks.values()) else 0


if __name__ == "__main__":
    sys.exit(main())
