#!/usr/bin/env python3
"""Build Cumadh's Windows installer, dist/Cumadh-<version>-x64.msi (ADR-027).

    python tools/package_windows.py                # configure if needed, build, stage, MSI
    python tools/package_windows.py --skip-build   # package the existing release build

Steps:
  1. configure (only if the build folder has no CMakeCache.txt) and build `cumadh` with the
     windows-msvc-release preset;
  2. stage a self-contained copy with `cmake --install --config Release` into
     <build>/package/stage (cmake/CumadhInstall.cmake deploys Qt, the other DLLs, the
     Visual C++ runtime, assets, user guide and licence texts itself; vcpkg's Qt has no windeployqt,
     so the script only checks that Qt's DLLs and plugins are there), and check that the
     staged cumadh.exe's version resource carries the project version (lab tools detect an
     install by that file version);
  3. write LICENSE as RTF for the installer's licence page;
  4. `wix build` packaging/windows/cumadh.wxs into dist/, then `wix msi validate` (ICEs).

Needs: the build environment of CLAUDE.md §Testing (VCPKG_ROOT, Visual Studio 2022) and
the WiX Toolset 5 .NET tool (`dotnet tool install --global wix --version 5.0.2`). The
WixToolset.UI.wixext extension is added to WiX's per-user cache on first use (a NuGet
download). The MSI is unsigned (docs/user/install-windows.md, "Unsigned build").
"""

import argparse
import ctypes
import os
import pathlib
import re
import shutil
import subprocess
import sys

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
PRESET = "windows-msvc-release"
WIX_VERSION = "5.0.2"
UI_EXTENSION = "WixToolset.UI.wixext"
# What a staged tree must hold for the app to start on a machine with no developer tools.
REQUIRED_FILES = [
    "cumadh.exe", "Qt6Core.dll", "Qt6Gui.dll", "Qt6Widgets.dll", "qt.conf",
    "platforms/qwindows.dll", "styles/qmodernwindowsstyle.dll",
    "vcruntime140.dll", "msvcp140.dll", "vcomp140.dll",
    "assets/stamps/index.json", "assets/stencils/index.json", "assets/environments/studio.exr",
    "assets/tutorial/tutorial_head.obj", "assets/starters/index.json", "assets/starters/Sphere.obj",
    "docs/index.md", "docs/hotkeys.md",
    "LICENSE",
]


def run(command, **kwargs):
    print("+ " + " ".join(str(part) for part in command), flush=True)
    subprocess.run([str(part) for part in command], check=True, **kwargs)


def project_version(build_dir):
    """CMAKE_PROJECT_VERSION from the build's cache (the `project(cumadh VERSION ...)`)."""
    cache = (build_dir / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    match = re.search(r"^CMAKE_PROJECT_VERSION:STATIC=(\d+)\.(\d+)\.(\d+)\s*$", cache, re.MULTILINE)
    if not match:
        sys.exit("package_windows: no CMAKE_PROJECT_VERSION in CMakeCache.txt")
    major, minor, patch = (int(part) for part in match.groups())
    # MSI ProductVersion limits: major and minor below 256, build below 65536.
    if major > 255 or minor > 255 or patch > 65535:
        sys.exit(f"package_windows: version {major}.{minor}.{patch} does not fit an MSI ProductVersion")
    return f"{major}.{minor}.{patch}"


def version_resource(exe):
    """cumadh.exe's version resource (src/app/cumadh.rc.in), read with the Windows version API:
    {"FileVersion": "a.b.c.d", "ProductVersion": "a.b.c.d"} from its fixed part and the strings
    of its U.S. English, Unicode block. Empty if the file has none."""
    api = ctypes.WinDLL("version")
    api.GetFileVersionInfoSizeW.argtypes = [ctypes.c_wchar_p, ctypes.c_void_p]
    api.GetFileVersionInfoSizeW.restype = ctypes.c_uint32
    api.GetFileVersionInfoW.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_void_p]
    api.GetFileVersionInfoW.restype = ctypes.c_int
    api.VerQueryValueW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_void_p),
                                   ctypes.POINTER(ctypes.c_uint32)]
    api.VerQueryValueW.restype = ctypes.c_int
    size = api.GetFileVersionInfoSizeW(str(exe), None)
    if size == 0:
        return {}
    data = ctypes.create_string_buffer(size)
    if not api.GetFileVersionInfoW(str(exe), 0, size, data):
        return {}

    def query(name):
        pointer = ctypes.c_void_p()
        length = ctypes.c_uint32()
        if not api.VerQueryValueW(data, name, ctypes.byref(pointer), ctypes.byref(length)) or not pointer:
            return None, 0
        return pointer, length.value

    result = {}
    fixed, length = query("\\")
    if fixed and length >= 52:  # VS_FIXEDFILEINFO: signature, struct version, then the versions
        words = ctypes.cast(fixed, ctypes.POINTER(ctypes.c_uint32 * 13)).contents
        if words[0] == 0xFEEF04BD:
            def dotted(ms, ls):
                return f"{ms >> 16}.{ms & 0xFFFF}.{ls >> 16}.{ls & 0xFFFF}"
            result["FileVersion"] = dotted(words[2], words[3])
            result["ProductVersion"] = dotted(words[4], words[5])
    for name in ("ProductName", "CompanyName", "OriginalFilename"):
        text, length = query(f"\\StringFileInfo\\040904B0\\{name}")
        if text:
            result[name] = ctypes.wstring_at(text.value, max(length - 1, 0))
    return result


def check_version_resource(exe, version):
    """Exits unless `exe` carries `version` (a.b.c) and Cumadh's names in its version resource."""
    found = version_resource(exe)
    expected = {
        "FileVersion": f"{version}.0",
        "ProductVersion": f"{version}.0",
        "ProductName": "Cumadh",
        "CompanyName": "Cumadh contributors",  # the MSI's Manufacturer (packaging/windows/cumadh.wxs)
        "OriginalFilename": "cumadh.exe",
    }
    wrong = [f"{key} is {found.get(key)!r}, not {value!r}" for key, value in expected.items()
             if found.get(key) != value]
    if wrong:
        sys.exit(f"package_windows: {exe}'s version resource: " + "; ".join(wrong))
    print(f"package_windows: {exe.name} file version {found['FileVersion']}", flush=True)


def license_rtf(text):
    """Plain text as a minimal RTF document: monospaced, one \\par per line."""
    body = []
    for line in text.splitlines():
        escaped = line.replace("\\", "\\\\").replace("{", "\\{").replace("}", "\\}")
        escaped = "".join(ch if ord(ch) < 128 else f"\\u{ord(ch)}?" for ch in escaped)
        body.append(escaped + "\\par")
    return ("{\\rtf1\\ansi\\deff0{\\fonttbl{\\f0\\fmodern Consolas;}}\\f0\\fs16\n" + "\n".join(body)
            + "\n}\n")


def find_wix():
    found = shutil.which("wix")
    if found:
        return pathlib.Path(found)
    default = pathlib.Path(os.environ.get("USERPROFILE", "")) / ".dotnet" / "tools" / "wix.exe"
    if default.exists():
        return default
    sys.exit(f"package_windows: WiX not found; install it with "
             f"`dotnet tool install --global wix --version {WIX_VERSION}`")


def ensure_ui_extension(wix):
    listed = subprocess.run([str(wix), "extension", "list", "-g"], capture_output=True, text=True).stdout
    if f"{UI_EXTENSION} {WIX_VERSION}" not in listed:
        run([wix, "extension", "add", "-g", f"{UI_EXTENSION}/{WIX_VERSION}"])


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--skip-build", action="store_true",
                        help="package the existing release build without building")
    parser.add_argument("--build-dir", type=pathlib.Path, default=REPO_ROOT / "build" / PRESET,
                        help=f"the release build folder (default build/{PRESET})")
    parser.add_argument("--out-dir", type=pathlib.Path, default=REPO_ROOT / "dist",
                        help="where the MSI goes (default dist/)")
    args = parser.parse_args()
    if sys.platform != "win32":
        sys.exit("package_windows: Windows only")
    build_dir = args.build_dir.resolve()

    # 1. Build.
    if not args.skip_build:
        if not (build_dir / "CMakeCache.txt").exists():
            run(["cmake", "--preset", PRESET], cwd=REPO_ROOT)
        run(["cmake", "--build", build_dir, "--config", "Release", "--target", "cumadh", "--", "/m"], cwd=REPO_ROOT)
    version = project_version(build_dir)

    # 2. Stage.
    package_dir = build_dir / "package"
    stage = package_dir / "stage"
    if stage.exists():
        shutil.rmtree(stage)
    run(["cmake", "--install", build_dir, "--config", "Release", "--prefix", stage])
    missing = [name for name in REQUIRED_FILES if not (stage / name).exists()]
    if missing:
        sys.exit("package_windows: the staged tree lacks " + ", ".join(missing))
    check_version_resource(stage / "cumadh.exe", version)

    # 3. Licence page.
    (package_dir / "license.rtf").write_text(
        license_rtf((REPO_ROOT / "LICENSE").read_text(encoding="utf-8")), encoding="ascii")

    # 4. MSI.
    wix = find_wix()
    ensure_ui_extension(wix)
    out_dir = args.out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    msi = out_dir / f"Cumadh-{version}-x64.msi"
    run([wix, "build", REPO_ROOT / "packaging" / "windows" / "cumadh.wxs",
         "-arch", "x64",
         "-ext", UI_EXTENSION,
         "-d", f"Version={version}",
         # The trailing separator lets the .wxs write !(bindpath.stage)cumadh.exe.
         "-bindpath", f"stage={stage}{os.sep}",
         "-bindpath", REPO_ROOT / "packaging" / "windows",
         "-bindpath", package_dir,
         "-intermediatefolder", package_dir / "wixobj",
         "-o", msi])
    # Windows Installer's consistency checks (ICEs); `wix build` does not run them. ICE61
    # warns about AllowSameVersionUpgrades, which is intended (ADR-027).
    run([wix, "msi", "validate", "-intermediatefolder", package_dir / "validate", msi])
    size_mib = msi.stat().st_size / (1 << 20)
    print(f"package_windows: {msi} ({size_mib:.1f} MiB, version {version}, unsigned)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
