#!/usr/bin/env python3
"""Regenerate golden test outputs in tests/golden/ (PRD §7).

    python tools/regen_golden.py stroke                          # the stroke sampler fixture
    python tools/regen_golden.py stroke --build-dir build/linux-gcc-debug
    python tools/regen_golden.py brushes                         # the brushes' positions
    python tools/regen_golden.py brushes --images                # ... and their reference images
    python tools/regen_golden.py stamp                           # the stamp weight grid
    python tools/regen_golden.py pbr                             # the lit-shading image
    python tools/regen_golden.py guides                          # the guide-curve remesh pair

Golden outputs change only through this script, and only on purpose: after running it,
review `git diff tests/golden` line by line and explain the change in the commit
message. A diff you cannot explain is a regression, not a new golden.

Targets:
  stroke  tests/golden/stroke_sampler.json: the dab list the stroke sampler gives for
          the recorded pen stroke and brush preset stored in the same file. The input
          and preset are kept; only "dabs" is recomputed. Runs the hidden Catch2 test
          "[regen-golden]" in cumadh_headless, so build it first.
  brushes tests/golden/brush_<id>.json: per brush (the 17 of PRD M2), a recorded
          stroke on the level-3 quad sphere and the positions it leaves (PRD M2 golden
          brush tests), plus brush_sculpt_mirror_x.json (the Sculpt stroke with World X
          symmetry, tests/sculpt/symmetry_golden_test.cpp). Inputs are kept (a missing file starts from the defaults in
          tests/sculpt/brush_golden_test.cpp); only "moved" is recomputed. Runs the
          hidden test "[regen-golden-brushes]" in cumadh_headless. With --images it then
          also runs `cumadh --golden-brushes --golden-write`, which renders each result
          and rewrites tests/golden/brush_<id>.png (needs a GPU and the cumadh build).
          Look at the images (git shows them side by side) as well as the diff:
          a golden that encodes a broken brush protects the breakage.
  stamp   tests/golden/stamp_weights.json: the weights a fixed stamp image on a fixed dab
          frame gives on a grid of points (tests/sculpt/stamp_golden_test.cpp holds the
          inputs; the file holds only the weights). Runs the hidden test
          "[regen-golden-stamp]" in cumadh_headless.
  pbr     tests/golden/pbr_sphere.png: the sphere in lit shading under the default studio
          environment and lights (ADR-018). Runs `cumadh --smoke-pbr --golden-write` (needs a
          GPU and the cumadh build); the smoke test's other checks must pass too. Look at the
          image: it encodes the whole lighting model.
  guides  tests/golden/guides_off.png, guides_on.png: the test head remeshed to 10 000 quads
          without and with the guide curves drawn round its eyes and mouth, in wireframe with
          the curves over it (PRD M5's guide must, ADR-026). Runs `cumadh --smoke-guides
          --golden-write` (needs a GPU and the cumadh build). The pair is the reviewer's sign-off:
          look at both, side by side; the loops must follow the curves in guides_on.png.
"""

import argparse
import os
import pathlib
import subprocess
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
TARGETS = {
    "stroke": {"executable": "cumadh_headless", "tag": "[regen-golden]", "fixture": "tests/golden/stroke_sampler.json"},
    "brushes": {"executable": "cumadh_headless", "tag": "[regen-golden-brushes]", "fixture": "tests/golden/brush_*"},
    "stamp": {"executable": "cumadh_headless", "tag": "[regen-golden-stamp]", "fixture": "tests/golden/stamp_weights.json"},
    "guides": {"executable": "cumadh", "args": ["--smoke-guides", "--golden-write", "--golden-dir", "tests/golden"],
               # Wireframe lines are one framebuffer pixel wide: the scale factor is pinned, as ctest pins it.
               "env": {"QT_ENABLE_HIGHDPI_SCALING": "0", "QT_SCALE_FACTOR": "1.5"}, "fixture": "tests/golden/guides_*"},
    "pbr": {"executable": "cumadh", "args": ["--smoke-pbr", "--golden-write", "--golden-dir", "tests/golden"],
            "fixture": "tests/golden/pbr_sphere.png"},
}


def find_executable(build_dir, name):
    """The test executable under build_dir; multi-config generators put it in Debug/ or Release/."""
    matches = [path for path in build_dir.rglob(f"{name}*") if path.is_file() and path.stem == name
               and path.suffix in ("", ".exe")]
    if not matches:
        return None
    return max(matches, key=lambda path: path.stat().st_mtime)  # the most recently built


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("target", choices=sorted(TARGETS))
    parser.add_argument("--build-dir", default="build/windows-msvc-debug",
                        help="build directory that holds the test executable (default: %(default)s)")
    parser.add_argument("--images", action="store_true",
                        help="brushes: also rewrite the reference images with cumadh --golden-brushes --golden-write")
    args = parser.parse_args()

    target = TARGETS[args.target]
    build_dir = (REPO_ROOT / args.build_dir).resolve()
    executable = find_executable(build_dir, target["executable"])
    if executable is None:
        print(f"{target['executable']} not found under {build_dir}; build it first", file=sys.stderr)
        return 2

    command = [str(executable)] + target.get("args", [target.get("tag")])
    print("running " + " ".join(command))
    result = subprocess.run(command, cwd=REPO_ROOT, env={**os.environ, **target.get("env", {})})
    if result.returncode != 0:
        print("regeneration failed; the fixture may be partly written, restore it with git", file=sys.stderr)
        return result.returncode

    if args.images:
        if args.target != "brushes":
            print("--images applies to the brushes target only", file=sys.stderr)
            return 2
        app = find_executable(build_dir, "cumadh")
        if app is None:
            print(f"cumadh not found under {build_dir}; build it first", file=sys.stderr)
            return 2
        golden_dir = REPO_ROOT / "tests" / "golden"
        print(f"running {app} --golden-brushes --golden-write --golden-dir {golden_dir}")
        result = subprocess.run([str(app), "--golden-brushes", "--golden-write", "--golden-dir", str(golden_dir)],
                                cwd=REPO_ROOT)
        if result.returncode != 0:
            print("image regeneration failed", file=sys.stderr)
            return result.returncode

    status = subprocess.run(["git", "status", "--porcelain", "--", target["fixture"]], cwd=REPO_ROOT,
                            capture_output=True, text=True).stdout.strip()
    if not status:
        print(f"{target['fixture']}: unchanged")
    elif status.startswith("??"):
        print(f"{target['fixture']}: new file")
    else:
        diff = subprocess.run(["git", "diff", "--stat", "--", target["fixture"]], cwd=REPO_ROOT,
                              capture_output=True, text=True)
        print(diff.stdout.strip())
    print(f"Review the change before committing: git diff -- {target['fixture']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
