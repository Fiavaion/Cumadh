#!/usr/bin/env python3
"""Check (default) or fix C++ formatting with clang-format.

    python tools/check_format.py            # exit 1 if any file needs formatting
    python tools/check_format.py --fix      # rewrite files in place

Uses the clang-format on PATH unless --clang-format or $CLANG_FORMAT names another.
CI pins clang-format 23 (see .github/workflows/ci.yml); other major versions may
format slightly differently.

It also fails (in both modes; never fixed automatically) on C0 control characters other
than tab, line feed and carriage return in any tracked text file: a "\\a" or "\\v" typed
through a tool that interprets escapes turns into BEL or VT and corrupts paths in docs.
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


TEXT_EXTENSIONS = {
    ".h", ".hpp", ".cpp", ".cc", ".c", ".md", ".txt", ".cmake", ".py", ".ps1", ".psm1", ".sh",
    ".wxs", ".wxl", ".ts", ".json", ".in", ".vert", ".frag", ".comp", ".glsl", ".html", ".css",
    ".yml", ".yaml", ".rc", ".qrc", ".xml", ".desktop", ".plist", ".clang-format", ".gitignore",
    ".gitattributes",
}
TEXT_NAMES = {"CMakeLists.txt", "CMakePresets.json", "LICENSE", "README", ".clang-format"}
# Every C0 control character and DEL except \t (0x09), \n (0x0A) and \r (0x0D).
CONTROL_BYTES = frozenset(range(0x00, 0x09)) | {0x0B, 0x0C} | frozenset(range(0x0E, 0x20)) | {0x7F}


def text_files():
    """The repository's text files: git's tracked files when git is available, otherwise
    a walk that skips build trees and the .git folder."""
    try:
        listed = subprocess.run(["git", "-C", str(REPO_ROOT), "ls-files", "-z"], capture_output=True,
                                check=True).stdout.decode("utf-8").split("\0")
        paths = [REPO_ROOT / name for name in listed if name]
    except (OSError, subprocess.CalledProcessError):
        skip = {".git", "build", "out"}
        paths = [p for p in REPO_ROOT.rglob("*") if not skip.intersection(p.relative_to(REPO_ROOT).parts)]
    for path in sorted(paths):
        if (path.suffix in TEXT_EXTENSIONS or path.name in TEXT_NAMES) and path.is_file():
            yield path


def control_character_failures():
    """One "file:line: byte 0xNN" message per line holding a forbidden control character."""
    failures = []
    for path in text_files():
        for number, line in enumerate(path.read_bytes().split(b"\n"), start=1):
            bad = sorted({byte for byte in line if byte in CONTROL_BYTES})
            if bad:
                codes = ", ".join(f"0x{byte:02X}" for byte in bad)
                failures.append(f"{path.relative_to(REPO_ROOT).as_posix()}:{number}: control character {codes}")
    return failures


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

    control = control_character_failures()
    for failure in control:
        print(failure, file=sys.stderr)
    if control:
        print("Control characters found: replace each with the text it stood for (e.g. \\a, \\v).",
              file=sys.stderr)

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
    return returncode or (1 if control else 0)


if __name__ == "__main__":
    sys.exit(main())
