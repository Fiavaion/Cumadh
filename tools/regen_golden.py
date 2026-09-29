#!/usr/bin/env python3
"""Regenerate golden test outputs in tests/golden/ (PRD §7).

    python tools/regen_golden.py stroke                          # the stroke sampler fixture
    python tools/regen_golden.py stroke --build-dir build/linux-gcc-debug

Golden outputs change only through this script, and only on purpose: after running it,
review `git diff tests/golden` line by line and explain the change in the commit
message. A diff you cannot explain is a regression, not a new golden.

Targets:
  stroke  tests/golden/stroke_sampler.json: the dab list the stroke sampler gives for
          the recorded pen stroke and brush preset stored in the same file. The input
          and preset are kept; only "dabs" is recomputed. Runs the hidden Catch2 test
          "[regen-golden]" in cre_headless, so build it first.
"""

import argparse
import pathlib
import subprocess
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
TARGETS = {
    "stroke": {"executable": "cre_headless", "tag": "[regen-golden]", "fixture": "tests/golden/stroke_sampler.json"},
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
    args = parser.parse_args()

    target = TARGETS[args.target]
    build_dir = (REPO_ROOT / args.build_dir).resolve()
    executable = find_executable(build_dir, target["executable"])
    if executable is None:
        print(f"{target['executable']} not found under {build_dir}; build it first", file=sys.stderr)
        return 2

    print(f"running {executable} {target['tag']}")
    result = subprocess.run([str(executable), target["tag"]], cwd=REPO_ROOT)
    if result.returncode != 0:
        print("regeneration failed; the fixture may be partly written, restore it with git", file=sys.stderr)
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
