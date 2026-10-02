#!/usr/bin/env python3
"""Check (default) or fix C++ formatting with clang-format.

    python tools/check_format.py            # exit 1 if any file needs formatting
    python tools/check_format.py --fix      # rewrite files in place

Uses the clang-format on PATH unless --clang-format or $CLANG_FORMAT names another.
CI pins clang-format 23 (see .github/workflows/ci.yml); other major versions may
format slightly differently.
"""

import argparse
import os
import pathlib
import shutil
import subprocess
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE_DIRS = ["src", "tests"]
EXTENSIONS = {".h", ".hpp", ".cpp", ".cc"}


def source_files():
    for directory in SOURCE_DIRS:
        for path in sorted((REPO_ROOT / directory).rglob("*")):
            if path.suffix in EXTENSIONS and path.is_file():
                yield path


def batches(files, prefix, limit=24000):
    """Split `files` into runs whose command line (after `prefix`) stays under `limit`
    characters, well below Windows' 32 767."""
    run = []
    length = sum(len(part) + 1 for part in prefix)
    for path in files:
        if run and length + len(path) + 1 > limit:
            yield run
            run = []
            length = sum(len(part) + 1 for part in prefix)
        run.append(path)
        length += len(path) + 1
    if run:
        yield run


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--fix", action="store_true", help="format files in place")
    parser.add_argument("--clang-format", default=os.environ.get("CLANG_FORMAT", "clang-format"))
    args = parser.parse_args()

    executable = shutil.which(args.clang_format)
    if executable is None:
        print(f"clang-format not found: {args.clang_format}", file=sys.stderr)
        return 2

    files = [str(path) for path in source_files()]
    version = subprocess.run([executable, "--version"], capture_output=True, text=True).stdout.strip()
    print(f"{version}\n{len(files)} files")

    mode = ["-i"] if args.fix else ["--dry-run", "--Werror"]
    # In batches: one command line with every file passes Windows' 32 k limit from a deep
    # checkout path (WinError 206, LESSON-BUILD-019).
    returncode = 0
    for batch in batches(files, [executable, *mode]):
        result = subprocess.run([executable, *mode, *batch])
        returncode = returncode or result.returncode
    if returncode != 0 and not args.fix:
        print("Formatting check failed. Run: python tools/check_format.py --fix", file=sys.stderr)
    return returncode


if __name__ == "__main__":
    sys.exit(main())
