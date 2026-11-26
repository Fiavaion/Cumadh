#!/usr/bin/env bash
# Build Cumadh's Linux AppImage, dist/Cumadh-<version>-x86_64.AppImage (ADR-029):
#
#   tools/package_linux.sh --linuxdeploy ~/tools/linuxdeploy-x86_64.AppImage
#   CUMADH_QT_PREFIX=~/Qt/6.11.2/gcc_64 tools/package_linux.sh --linuxdeploy ...   # a prebuilt Qt
#   tools/package_linux.sh --skip-build --smoke     # repackage, then run the AppImage's self-test
#   tools/package_linux.sh --dry-run                # print every command, run none
#
# Steps:
#   1. configure (only if the build folder has no CMakeCache.txt) and build `cumadh` with the
#      linux-gcc-release preset (with CUMADH_QT_PREFIX, as CI does: vcpkg's qt feature off and that
#      Qt on CMAKE_PREFIX_PATH);
#   2. lay out the AppDir with `cmake --install --prefix build/linux-gcc-release/package/AppDir/usr`
#      (cmake/CumadhInstallLinux.cmake: bin/cumadh, qt.conf, Qt's xcb plugin, the desktop file, icon,
#      MIME type, assets, licences) and check it;
#   3. run linuxdeploy: it copies into usr/lib the libraries cumadh and Qt's plugins load (found
#      with ldd, vcpkg's lib folder and a prebuilt Qt's on LD_LIBRARY_PATH; each plugin folder
#      is named, as --deploy-deps-only does not look into subfolders) except those on its
#      exclude list, which must come from the system (glibc, X11/xcb, fontconfig, libGL; the
#      Vulkan loader is excluded here explicitly), sets their RPATHs, links AppRun to
#      usr/bin/cumadh, and its bundled AppImage plugin writes the AppImage;
#   4. check that nothing in the AppDir needs a library it lacks, and with --smoke run the
#      AppImage's `cumadh --smoke` (it needs a display and a Vulkan driver).
#
# Qt's plugins are installed by CMake and their libraries deployed with --deploy-deps-only, not by
# linuxdeploy-plugin-qt: that plugin needs the shipped Qt's qmake and picks plugins by its own
# rules (platform themes, image formats, GL integrations), while Cumadh ships exactly the plugin its
# tests run with, as on Windows and macOS.
#
# Options (or the environment variable named):
#   --linuxdeploy PATH   LINUXDEPLOY; default linuxdeploy-x86_64.AppImage or linuxdeploy on PATH.
#                        From https://github.com/linuxdeploy/linuxdeploy/releases (MIT; the
#                        AppImage includes the AppImage plugin). Record the file's SHA-256 with
#                        the release (docs/user/install-linux.md)
#   --qt-prefix DIR      CUMADH_QT_PREFIX; a prebuilt Qt (an official or aqtinstall gcc_64 folder)
#                        instead of vcpkg's: configures with it and lets linuxdeploy find its
#                        libraries (DIR/lib). Default: vcpkg's Qt (the qt feature)
#   --out-dir DIR        where the AppImage goes (default dist/)
#   --skip-build         package the existing build
#   --smoke              run `cumadh --smoke` from the finished AppImage
#   --dry-run            print the commands instead of running them
#
# Needs: the build environment of the linux-gcc presets (GCC, CMake >= 3.28, Ninja, VCPKG_ROOT),
# file(1) and, to run AppImages (linuxdeploy is one), FUSE 2 or APPIMAGE_EXTRACT_AND_RUN=1
# (containers). With a prebuilt Qt (CUMADH_QT_PREFIX), the X11/xcb and OpenGL runtime libraries
# its xcb plugin loads (Ubuntu: libxcb-cursor0, libxkbcommon-x11-0, libopengl0 and the
# libxcb-* packages CI installs). The AppImage runs on distributions whose glibc is at least
# the build machine's: build on the oldest one to support.

set -euo pipefail

REPO_ROOT=$(cd "$(dirname "$0")/.." && pwd)
PRESET=linux-gcc-release

LINUXDEPLOY=${LINUXDEPLOY:-}
QT_PREFIX=${CUMADH_QT_PREFIX:-}
OUT_DIR="$REPO_ROOT/dist"
SKIP_BUILD=0
SMOKE=0
DRY_RUN=0

die() {
    echo "package_linux: $*" >&2
    exit 1
}

usage() {
    sed -n '2,/^# the build machine.s: build on the oldest/p' "$0" | sed 's/^# \{0,1\}//'
    exit "${1:-0}"
}

while [ $# -gt 0 ]; do
    case "$1" in
    --linuxdeploy) LINUXDEPLOY=${2:?--linuxdeploy needs a value}; shift 2 ;;
    --qt-prefix) QT_PREFIX=${2:?--qt-prefix needs a value}; shift 2 ;;
    --out-dir) OUT_DIR=${2:?--out-dir needs a value}; shift 2 ;;
    --skip-build) SKIP_BUILD=1; shift ;;
    --smoke) SMOKE=1; shift ;;
    --dry-run) DRY_RUN=1; shift ;;
    -h | --help) usage 0 ;;
    *) echo "package_linux: unknown option $1" >&2; usage 2 ;;
    esac
done

# Prints a command, then runs it unless this is a dry run.
run() {
    printf '+'
    printf ' %q' "$@"
    printf '\n'
    if [ "$DRY_RUN" = 0 ]; then
        "$@"
    fi
}

if [ -z "$LINUXDEPLOY" ]; then
    LINUXDEPLOY=$(command -v linuxdeploy-x86_64.AppImage || command -v linuxdeploy || true)
fi
if [ "$DRY_RUN" = 0 ]; then
    [ "$(uname -s)" = Linux ] || die "Linux only (try --dry-run to see the commands)"
    [ "$(uname -m)" = x86_64 ] || die "x86_64 only (the linux-gcc presets' x64-linux-dynamic triplet)"
    [ -n "$LINUXDEPLOY" ] && [ -x "$LINUXDEPLOY" ] || die "linuxdeploy not found: give --linuxdeploy PATH"
    for tool in cmake ninja ldd file; do
        command -v "$tool" >/dev/null || die "$tool not found"
    done
    if [ -n "$QT_PREFIX" ]; then
        [ -d "$QT_PREFIX/lib" ] || die "no Qt libraries in $QT_PREFIX/lib (CUMADH_QT_PREFIX, --qt-prefix)"
    fi
else
    LINUXDEPLOY=${LINUXDEPLOY:-linuxdeploy-x86_64.AppImage}
fi

BUILD_DIR="$REPO_ROOT/build/$PRESET"
APPDIR="$BUILD_DIR/package/AppDir"

# --- 1. Build. ---------------------------------------------------------------------------
if [ "$SKIP_BUILD" = 0 ]; then
    if [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
        if [ -n "$QT_PREFIX" ]; then
            run cmake --preset "$PRESET" "-DVCPKG_MANIFEST_FEATURES=" "-DCMAKE_PREFIX_PATH=$QT_PREFIX"
        else
            run cmake --preset "$PRESET"
        fi
    fi
    run cmake --build "$BUILD_DIR" --target cumadh
fi

# The project version and vcpkg's library folder, from the build's cache (CMakeLists.txt and the
# preset's values in a dry run).
cache_value() {
    if [ -f "$BUILD_DIR/CMakeCache.txt" ]; then
        sed -n "s/^$1:[A-Z]*=//p" "$BUILD_DIR/CMakeCache.txt" | head -n 1
    fi
}
VERSION=$(cache_value CMAKE_PROJECT_VERSION)
if [ -z "$VERSION" ]; then
    VERSION=$(sed -n 's/^ *VERSION \([0-9][0-9.]*\)$/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -n 1)
fi
[ -n "$VERSION" ] || die "no project version found"
VCPKG_INSTALLED=$(cache_value VCPKG_INSTALLED_DIR)
VCPKG_TRIPLET=$(cache_value VCPKG_TARGET_TRIPLET)
VCPKG_LIB_DIR="${VCPKG_INSTALLED:-$REPO_ROOT/vcpkg_installed}/${VCPKG_TRIPLET:-x64-linux-dynamic}/lib"
APPIMAGE="$OUT_DIR/Cumadh-$VERSION-x86_64.AppImage"

# --- 2. AppDir. ----------------------------------------------------------------------------
run rm -rf "$APPDIR"
run cmake --install "$BUILD_DIR" --prefix "$APPDIR/usr"
if [ "$DRY_RUN" = 0 ]; then
    missing=""
    for name in usr/bin/cumadh usr/bin/qt.conf usr/plugins/platforms/libqxcb.so \
        usr/share/applications/cumadh.desktop usr/share/icons/hicolor/256x256/apps/cumadh.png \
        usr/share/mime/packages/cumadh.xml usr/share/cumadh/assets/stamps/index.json \
        usr/share/cumadh/assets/stencils/index.json usr/share/cumadh/assets/environments/studio.exr \
        usr/share/doc/cumadh/LICENSE; do
        [ -e "$APPDIR/$name" ] || missing="$missing $name"
    done
    [ -z "$missing" ] || die "the AppDir lacks$missing"
fi

# --- 3. linuxdeploy. -----------------------------------------------------------------------
# Each folder of Qt plugins the install laid out (platforms/ today): --deploy-deps-only takes
# the files in the folder it is given, not those in its subfolders.
DEPLOY_DEPS=()
if [ "$DRY_RUN" = 0 ]; then
    for dir in "$APPDIR"/usr/plugins/*/; do
        DEPLOY_DEPS+=(--deploy-deps-only "${dir%/}")
    done
    [ ${#DEPLOY_DEPS[@]} -gt 0 ] || die "the AppDir has no plugin folders under usr/plugins"
else
    DEPLOY_DEPS=(--deploy-deps-only "$APPDIR/usr/plugins/platforms")
fi
LIBRARY_PATH="$VCPKG_LIB_DIR${QT_PREFIX:+:$QT_PREFIX/lib}${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
run mkdir -p "$OUT_DIR"
run rm -f "$APPIMAGE"
run env "LD_LIBRARY_PATH=$LIBRARY_PATH" \
    "LDAI_OUTPUT=$APPIMAGE" "LINUXDEPLOY_OUTPUT_VERSION=$VERSION" \
    "$LINUXDEPLOY" --appdir "$APPDIR" \
    --executable "$APPDIR/usr/bin/cumadh" \
    --desktop-file "$APPDIR/usr/share/applications/cumadh.desktop" \
    --icon-file "$APPDIR/usr/share/icons/hicolor/256x256/apps/cumadh.png" \
    "${DEPLOY_DEPS[@]}" \
    --exclude-library 'libvulkan.so*' \
    --output appimage

# --- 4. Check. -----------------------------------------------------------------------------
if [ "$DRY_RUN" = 0 ]; then
    [ -f "$APPIMAGE" ] || die "linuxdeploy wrote no $APPIMAGE"
    # Every ELF file in the AppDir finds its libraries without the build machine's folders.
    unresolved=""
    while IFS= read -r elf; do
        if env -u LD_LIBRARY_PATH ldd "$elf" | grep -q 'not found'; then
            unresolved="$unresolved\n  ${elf#"$APPDIR"/}: $(env -u LD_LIBRARY_PATH ldd "$elf" | grep 'not found' | tr -s ' \t' ' ' | tr '\n' ';')"
        fi
    done < <(find "$APPDIR/usr" -type f \( -name 'cumadh' -o -name '*.so*' \) -exec file {} + | grep ELF | cut -d: -f1)
    [ -z "$unresolved" ] || die "$(printf 'libraries missing from the AppDir:%b' "$unresolved")"
    for loader in "$APPDIR"/usr/lib/libvulkan.so*; do
        [ ! -e "$loader" ] || die "the AppDir carries a Vulkan loader ($loader); it must be the system's"
    done
    chmod +x "$APPIMAGE"
fi
if [ "$SMOKE" = 1 ]; then
    # Exit code 0: Cumadh started Vulkan through the system's loader and drew its viewport.
    run "$APPIMAGE" --smoke
fi

if [ "$DRY_RUN" = 1 ]; then
    echo "package_linux: dry run, nothing was run; the AppImage would be $APPIMAGE"
else
    echo "package_linux: $APPIMAGE (version $VERSION, x86_64)"
fi
