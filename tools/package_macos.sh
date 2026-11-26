#!/usr/bin/env bash
# Build Cumadh's macOS disk image, dist/Cumadh-<version>-macos-<arch>.dmg (ADR-029):
#
#   tools/package_macos.sh --identity "Developer ID Application: Your Name (TEAMID)" \
#                          --notary-profile cumadh-notary            # Apple Silicon DMG
#   tools/package_macos.sh --arch x86_64 --identity ... --notary-profile ...   # Intel DMG
#   tools/package_macos.sh --ad-hoc          # a test build for this Mac: ad-hoc signed, not notarised
#   tools/package_macos.sh --dry-run ...     # print every command, run none
#
# Steps:
#   1. configure (only if the build folder has no CMakeCache.txt) and build `cumadh` with the
#      macos-clang-release preset in build/macos-<arch>-package, with vcpkg's release-only
#      packaging triplet for the architecture (cmake/triplets/<arm64|x64>-osx-dynamic-package.cmake)
#      and its own vcpkg_installed folder;
#   2. assemble Cumadh.app with `cmake --install` into build/macos-<arch>-package/package/stage
#      (cmake/CumadhInstallMacOS.cmake: dylibs, Qt's plugins, the Vulkan loader and MoltenVK,
#      install names fixed, signed ad hoc) and check it: required files, every Mach-O built for
#      <arch> and for no newer macOS than LSMinimumSystemVersion;
#   3. sign every library and plugin, then the app, with the Developer ID under the hardened
#      runtime (packaging/macos/cumadh.entitlements) and a secure timestamp;
#   4. make the DMG (hdiutil: Cumadh.app and an Applications link) and sign it;
#   5. notarise it (xcrun notarytool submit --wait, credentials from a keychain profile) and staple
#      the ticket (xcrun stapler);
#   6. verify: Gatekeeper's assessment of the DMG and of the app inside it (spctl), the app's
#      signature, and `cumadh --smoke` (Vulkan starts and draws) run from the mounted image.
#
# Options (or the environment variable named):
#   --arch arm64|x86_64     CUMADH_ARCH; default this Mac's. x86_64 on Apple Silicon runs the build's
#                           tools under Rosetta 2 (softwareupdate --install-rosetta)
#   --identity NAME         CUMADH_SIGN_IDENTITY: the "Developer ID Application" certificate's name
#                           (security find-identity -v -p codesigning)
#   --notary-profile NAME   CUMADH_NOTARY_PROFILE: a profile made once with
#                           `xcrun notarytool store-credentials NAME`
#   --out-dir DIR           where the DMG goes (default dist/)
#   --skip-build            package the existing build
#   --no-smoke              skip `cumadh --smoke` (it needs a logged-in desktop session)
#   --ad-hoc                sign ad hoc, no notarisation: Gatekeeper refuses it on any other Mac
#   --dry-run               print the commands instead of running them
#
# Needs: macOS with Xcode's command line tools, CMake >= 3.28, Ninja, VCPKG_ROOT, Homebrew's
# molten-vk (the header Qt's build includes), and the Vulkan libraries to ship: the LunarG Vulkan
# SDK (VULKAN_SDK; preferred) or Homebrew's vulkan-loader and molten-vk (Apple Silicon only).
# No credential passes through this script: codesign uses the keychain, notarytool its profile.
# Written for the bash 3.2 that macOS ships.

set -euo pipefail

REPO_ROOT=$(cd "$(dirname "$0")/.." && pwd)
PRESET=macos-clang-release

ARCH=${CUMADH_ARCH:-}
IDENTITY=${CUMADH_SIGN_IDENTITY:-}
NOTARY_PROFILE=${CUMADH_NOTARY_PROFILE:-}
OUT_DIR="$REPO_ROOT/dist"
SKIP_BUILD=0
SMOKE=1
AD_HOC=0
DRY_RUN=0

die() {
    echo "package_macos: $*" >&2
    exit 1
}

usage() {
    sed -n '2,/^# Written for/p' "$0" | sed 's/^# \{0,1\}//'
    exit "${1:-0}"
}

while [ $# -gt 0 ]; do
    case "$1" in
    --arch) ARCH=${2:?--arch needs a value}; shift 2 ;;
    --identity) IDENTITY=${2:?--identity needs a value}; shift 2 ;;
    --notary-profile) NOTARY_PROFILE=${2:?--notary-profile needs a value}; shift 2 ;;
    --out-dir) OUT_DIR=${2:?--out-dir needs a value}; shift 2 ;;
    --skip-build) SKIP_BUILD=1; shift ;;
    --no-smoke) SMOKE=0; shift ;;
    --ad-hoc) AD_HOC=1; shift ;;
    --dry-run) DRY_RUN=1; shift ;;
    -h | --help) usage 0 ;;
    *) echo "package_macos: unknown option $1" >&2; usage 2 ;;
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

# --- Check the inputs. -------------------------------------------------------------------
if [ -z "$ARCH" ]; then
    ARCH=$(uname -m)
fi
case "$ARCH" in
arm64) TRIPLET=arm64-osx-dynamic-package ;;
x86_64) TRIPLET=x64-osx-dynamic-package ;;
*) die "--arch must be arm64 or x86_64, not $ARCH" ;;
esac
if [ "$AD_HOC" = 1 ]; then
    IDENTITY=-
elif [ -z "$IDENTITY" ] || [ -z "$NOTARY_PROFILE" ]; then
    if [ "$DRY_RUN" = 1 ]; then
        IDENTITY=${IDENTITY:-"Developer ID Application: <name> (<team>)"}
        NOTARY_PROFILE=${NOTARY_PROFILE:-"<profile>"}
    else
        die "give --identity and --notary-profile (docs/user/install-macos.md), or --ad-hoc for a local test build"
    fi
fi
if [ "$DRY_RUN" = 0 ]; then
    [ "$(uname -s)" = Darwin ] || die "macOS only (try --dry-run to see the commands)"
    for tool in cmake ninja xcrun codesign hdiutil spctl otool lipo ditto; do
        command -v "$tool" >/dev/null || die "$tool not found"
    done
    [ -n "${VCPKG_ROOT:-}" ] || [ "$SKIP_BUILD" = 1 ] || die "set VCPKG_ROOT to a vcpkg checkout"
    if [ "$ARCH" = x86_64 ] && [ "$(uname -m)" = arm64 ]; then
        arch -x86_64 /usr/bin/true 2>/dev/null || die "the x86_64 build needs Rosetta 2: softwareupdate --install-rosetta"
    fi
fi

BUILD_DIR="$REPO_ROOT/build/macos-$ARCH-package"
PACKAGE_DIR="$BUILD_DIR/package"
STAGE="$PACKAGE_DIR/stage"
APP="$STAGE/Cumadh.app"
ENTITLEMENTS="$REPO_ROOT/packaging/macos/cumadh.entitlements"

# --- 1. Build. ---------------------------------------------------------------------------
if [ "$SKIP_BUILD" = 0 ]; then
    if [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
        # The host triplet is the target's: an x86_64 build's tools (glslc, moc, lrelease) are
        # x86_64 too and run under Rosetta 2, so vcpkg never cross-compiles.
        run cmake --preset "$PRESET" -B "$BUILD_DIR" \
            "-DVCPKG_OVERLAY_TRIPLETS=$REPO_ROOT/cmake/triplets" \
            "-DVCPKG_TARGET_TRIPLET=$TRIPLET" "-DVCPKG_HOST_TRIPLET=$TRIPLET" \
            "-DVCPKG_INSTALLED_DIR=$BUILD_DIR/vcpkg_installed" \
            "-DCMAKE_OSX_ARCHITECTURES=$ARCH"
    fi
    run cmake --build "$BUILD_DIR" --target cumadh
fi

# The project version: from the build's cache, else from CMakeLists.txt (a dry run).
VERSION=""
if [ -f "$BUILD_DIR/CMakeCache.txt" ]; then
    VERSION=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=\([0-9.]*\)$/\1/p' "$BUILD_DIR/CMakeCache.txt")
fi
if [ -z "$VERSION" ]; then
    VERSION=$(sed -n 's/^ *VERSION \([0-9][0-9.]*\)$/\1/p' "$REPO_ROOT/CMakeLists.txt" | head -n 1)
fi
[ -n "$VERSION" ] || die "no project version found"
DMG="$OUT_DIR/Cumadh-$VERSION-macos-$ARCH.dmg"

# --- 2. Assemble and check Cumadh.app. ---------------------------------------------------------
run rm -rf "$STAGE"
run cmake --install "$BUILD_DIR" --prefix "$STAGE"

# The Mach-O files in the bundle: libraries and plugins (not the symlinks naming them), then
# the executable.
macho_files() {
    find "$APP/Contents/Frameworks" "$APP/Contents/PlugIns" -type f -name '*.dylib' | sort
    echo "$APP/Contents/MacOS/cumadh"
}

# version_gt A B: whether version A (major.minor[.patch]) is later than B.
version_gt() {
    awk -v a="$1" -v b="$2" 'BEGIN {
        split(a, x, "."); split(b, y, ".")
        for (i = 1; i <= 3; i++) {
            if (x[i] + 0 > y[i] + 0) exit 0
            if (x[i] + 0 < y[i] + 0) exit 1
        }
        exit 1
    }'
}

check_bundle() {
    local missing="" name file minimum minos problems=""
    for name in Contents/Info.plist Contents/MacOS/cumadh Contents/Resources/qt.conf Contents/Resources/cumadh.icns \
        Contents/PlugIns/platforms/libqcocoa.dylib Contents/Frameworks/libQt6Core.6.dylib \
        Contents/Frameworks/libQt6Gui.6.dylib Contents/Frameworks/libQt6Widgets.6.dylib \
        Contents/Frameworks/libvulkan.1.dylib Contents/Frameworks/libMoltenVK.dylib \
        Contents/Resources/vulkan/icd.d/MoltenVK_icd.json Contents/Resources/assets/stamps/index.json \
        Contents/Resources/assets/stencils/index.json Contents/Resources/assets/environments/studio.exr \
        Contents/Resources/LICENSE; do
        [ -e "$APP/$name" ] || missing="$missing $name"
    done
    [ -z "$missing" ] || die "Cumadh.app lacks$missing"
    plutil -lint "$APP/Contents/Info.plist" >/dev/null || die "Contents/Info.plist is not a valid property list"

    # Every Mach-O must hold the target architecture and need no newer macOS than the app
    # declares, or the app fails to start on the Macs it claims to support.
    minimum=$(/usr/libexec/PlistBuddy -c 'Print :LSMinimumSystemVersion' "$APP/Contents/Info.plist")
    while IFS= read -r file; do
        case " $(lipo -archs "$file") " in
        *" $ARCH "*) ;;
        *) problems="$problems\n  ${file#"$APP"/}: no $ARCH code ($(lipo -archs "$file"))" ;;
        esac
        for minos in $(otool -l "$file" | awk '$1 == "cmd" { cmd = $2 }
                $1 == "minos" && cmd == "LC_BUILD_VERSION" { print $2 }
                $1 == "version" && cmd == "LC_VERSION_MIN_MACOSX" { print $2 }'); do
            if version_gt "$minos" "$minimum"; then
                problems="$problems\n  ${file#"$APP"/}: built for macOS $minos, later than $minimum"
            fi
        done
    done < <(macho_files)
    [ -z "$problems" ] || die "$(printf 'Cumadh.app has Mach-O files that will not run on every Mac it supports:%b' "$problems")"
    echo "package_macos: Cumadh.app complete: $ARCH, macOS $minimum and later"
}
if [ "$DRY_RUN" = 0 ]; then
    check_bundle
else
    echo "+ (check Cumadh.app: required files, every Mach-O built for $ARCH and LSMinimumSystemVersion)"
fi

# --- 3. Sign. ------------------------------------------------------------------------------
# Inside out, never with --deep (Apple: sign each nested item, then the container). The
# hardened runtime and a secure timestamp are what notarisation requires.
sign() {
    if [ "$AD_HOC" = 1 ]; then
        run codesign --force --sign - "$@"
    else
        run codesign --force --timestamp --options runtime --sign "$IDENTITY" "$@"
    fi
}
if [ "$DRY_RUN" = 0 ]; then
    while IFS= read -r file; do
        [ "$file" = "$APP/Contents/MacOS/cumadh" ] || sign "$file"
    done < <(macho_files)
else
    sign "<each .dylib file in Cumadh.app/Contents/Frameworks and Contents/PlugIns>"
fi
sign --entitlements "$ENTITLEMENTS" "$APP"
run codesign --verify --deep --strict --verbose=2 "$APP"

# --- 4. Disk image. ------------------------------------------------------------------------
DMG_ROOT="$PACKAGE_DIR/dmg"
run rm -rf "$DMG_ROOT"
run mkdir -p "$DMG_ROOT" "$OUT_DIR"
run ditto "$APP" "$DMG_ROOT/Cumadh.app"
run ln -s /Applications "$DMG_ROOT/Applications"
run rm -f "$DMG"
# ASCII volume name, like the Windows install folder: safe in every script and mount path.
run hdiutil create -volname "Cumadh $VERSION" -srcfolder "$DMG_ROOT" -fs HFS+ -format UDZO -ov "$DMG"
if [ "$AD_HOC" = 0 ]; then
    run codesign --force --timestamp --sign "$IDENTITY" "$DMG"
fi

# --- 5. Notarise and staple. ---------------------------------------------------------------
if [ "$AD_HOC" = 0 ]; then
    SUBMISSION="$PACKAGE_DIR/notarytool-submit.json"
    if [ "$DRY_RUN" = 0 ]; then
        echo "+ xcrun notarytool submit $DMG --keychain-profile $NOTARY_PROFILE --wait --output-format json"
        xcrun notarytool submit "$DMG" --keychain-profile "$NOTARY_PROFILE" --wait --output-format json \
            >"$SUBMISSION" || true
        status=$(sed -n 's/.*"status" *: *"\([^"]*\)".*/\1/p' "$SUBMISSION" | head -n 1)
        submission_id=$(sed -n 's/.*"id" *: *"\([^"]*\)".*/\1/p' "$SUBMISSION" | head -n 1)
        if [ "$status" != Accepted ]; then
            if [ -n "$submission_id" ]; then
                xcrun notarytool log "$submission_id" --keychain-profile "$NOTARY_PROFILE" \
                    "$PACKAGE_DIR/notarytool-log.json" || true
            fi
            die "notarisation ${status:-failed} (submission ${submission_id:-none}): see $SUBMISSION and $PACKAGE_DIR/notarytool-log.json"
        fi
        echo "package_macos: notarised, submission $submission_id"
    else
        run xcrun notarytool submit "$DMG" --keychain-profile "$NOTARY_PROFILE" --wait --output-format json
    fi
    run xcrun stapler staple "$DMG"
    run xcrun stapler validate "$DMG"
fi

# --- 6. Verify. ----------------------------------------------------------------------------
if [ "$AD_HOC" = 0 ]; then
    # What Gatekeeper decides for a downloaded DMG: a notarised Developer ID signature.
    run spctl --assess --type open --context context:primary-signature --verbose=2 "$DMG"
fi
MOUNT="$PACKAGE_DIR/mount"
run mkdir -p "$MOUNT"
run hdiutil attach -nobrowse -readonly -noautoopen -mountpoint "$MOUNT" "$DMG"
if [ "$DRY_RUN" = 0 ]; then
    trap 'hdiutil detach "$MOUNT" >/dev/null 2>&1 || true' EXIT
fi
run codesign --verify --deep --strict --verbose=2 "$MOUNT/Cumadh.app"
if [ "$AD_HOC" = 0 ]; then
    run spctl --assess --type execute --verbose=2 "$MOUNT/Cumadh.app"
fi
if [ "$SMOKE" = 1 ]; then
    # Exit code 0: Cumadh started Vulkan through the bundled loader and MoltenVK and drew its
    # viewport. Its scratch profile leaves the user's settings alone.
    run "$MOUNT/Cumadh.app/Contents/MacOS/cumadh" --smoke
fi
run hdiutil detach "$MOUNT"
if [ "$DRY_RUN" = 0 ]; then
    trap - EXIT
fi

if [ "$DRY_RUN" = 1 ]; then
    echo "package_macos: dry run, nothing was run; the DMG would be $DMG"
elif [ "$AD_HOC" = 1 ]; then
    echo "package_macos: $DMG (version $VERSION, $ARCH, ad-hoc signed, NOT notarised: for this Mac only)"
else
    echo "package_macos: $DMG (version $VERSION, $ARCH, signed, notarised and stapled)"
fi
