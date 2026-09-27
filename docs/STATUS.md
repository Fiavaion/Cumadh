# STATUS.md: Cré

Short and current. Updated 2026-09-27.

## Now

**M0 (Foundation):** implemented. GitHub CI is green on all four jobs (Windows MSVC,
macOS clang, Linux GCC, clang-format; run 36345561099). Linux CI runs `cre --smoke` on
lavapipe. Also verified locally on Windows with a real GPU. M0 is done once the macOS
viewport has been checked by hand on a real Mac.

## M0 acceptance checklist (PRD §6)

| # | Criterion | Status | Evidence |
|---|---|---|---|
| 1 | `cmake --preset windows-msvc-debug && cmake --build` succeeds; same for mac/linux in CI | **pass** (local Windows; CI on all three OSes) | Windows debug + release: 0 warnings with `/W4 /WX`, `ctest` 22/22. Linux (GCC 13, `-Werror`, Qt 6.11.2 prebuilt): 22/22 |
| 2 | OBJ round trip of a 1 M-vertex mesh preserves positions bit-exactly | **pass** | `OBJ: 1M-vertex file round trip is bit-exact`: 1,000,000 vertices, random finite bit patterns incl. subnormals and -0, compared as `uint32_t` (Windows and Linux) |
| 3 | Viewport shows a Vulkan-cleared surface on Windows, macOS, Linux | Windows **pass** (local GPU); Linux **pass** (CI, lavapipe); macOS **needs a manual run on a real Mac** | `cre --smoke` → `PASS … cleared to rgb(38,44,56)`, exit 0, on an RTX 3080 and on lavapipe. CI cannot check macOS (see below) |
| 4 | clang-format check passes in CI | **pass** (CI and local) | `python tools/check_format.py` (clang-format 23.1.2) exit 0 |

Also verified:
- Core does not link Qt or Vulkan. The configure step walks the link graph of
  `cre_core`, `cre_io`, `cre_platform` and `cre_headless`. The ctest
  `cre_headless_imports_no_qt_or_vulkan` reads the binary's import table, and a control
  test confirms the same check flags `cre`'s Qt import.
- Unit tests: `core/math`; adjacency (single quad, cube, non-manifold edge, degenerate
  corners, empty mesh); OBJ (index forms, BOM, trailing comments, strict `v`/`vt`
  extras, subnormal parsing, UTF-8 paths in errors, save via temp file + rename).
- `--smoke` reads the frame back itself and decodes it by the swapchain's `colorFormat()`
  (B8G8R8A8 or R8G8B8A8), so it does not depend on how a given Qt version's `grab()`
  orders channels. It fails with exit 5 if the device is below Vulkan 1.3.

## Decisions made in M0

- **Qt: vcpkg locally and on macOS CI, prebuilt on Windows/Linux CI.** The `qt`
  manifest feature (on in the presets) builds qtbase 6.11.2 locally, about 90 minutes
  the first time. Windows and Linux CI configure with `-DVCPKG_MANIFEST_FEATURES=` and
  use official prebuilt Qt from install-qt-action: 6.11.2 on Linux, 6.10.3 on Windows
  (aqtinstall 3.3.0 cannot yet read Qt's per-arch Windows repository layout for 6.11).
  macOS CI builds qtbase[vulkan] 6.11.2 through vcpkg with a release-only overlay
  triplet (`cmake/triplets/arm64-osx-dynamic-release.cmake`), because the official
  prebuilt macOS Qt has no Vulkan (LESSON-BUILD-002). Qt's Cocoa plugin then needs the MoltenVK header, which comes from Homebrew `molten-vk` (header only; nothing links MoltenVK). A cold build took about 3 min on the
  runner (release only); the vcpkg binary cache (about 36 MiB) keeps it. `find_package(Qt6 6.7 …)` is the floor.
- **Vulkan headers always come from vcpkg** (`vulkan-headers`, a direct dependency;
  the app links `Vulkan::Headers`), with or without the `qt` feature. Qt loads the loader
  at run time: the GPU driver's `vulkan-1.dll` on Windows; on Linux the system
  `libvulkan1` (prebuilt Qt) or vcpkg's loader built with `xcb`/`xlib` (vcpkg Qt).
  The LunarG SDK is optional; Debug builds turn on its validation layer when present.
- **macOS MoltenVK:** vcpkg has no `moltenvk` port at this baseline. On a Mac:
  `brew install molten-vk`, then
  `VK_DRIVER_FILES=$(brew --prefix)/etc/vulkan/icd.d/MoltenVK_icd.json`. Untried.
- **Dynamic triplets** (`x64-windows`, `x64-linux-dynamic`, `arm64-osx-dynamic`), so Qt
  is dynamically linked (LGPL). Host triplet = target so vcpkg's Qt is built once.
- **Warnings are errors** (`/WX`, `-Werror`) on Cré's own targets only.
- **I/O lives in `src/io`** (CLAUDE.md layout) as the Qt/Vulkan-free target `cre_io`.
  Float parsing uses fast_float on every platform.
- **The M0 viewport lives in `src/app/viewport`**. `src/gpu` (RHI) and `src/render` start in M1.
- **Crash handler** writes one fixed line to stderr and nothing else, because nothing
  else is safe after a crash. POSIX: `write(2)` on an alternate signal stack. Windows:
  `WriteFile` with a reserved stack guarantee.

## Smoke test coverage by platform

| Platform | CI runs `cre --smoke`? | Why |
|---|---|---|
| Linux | yes | Mesa lavapipe (CPU Vulkan) under `xvfb-run` |
| Windows | no (`-LE gpu`) | GitHub runners have no GPU or Vulkan driver. A software ICD (SwiftShader, Mesa for Windows) could be added later |
| macOS | no (`-LE gpu`) | GitHub macOS runners are VMs without a usable Metal device for MoltenVK. **M0 needs one manual `cre --smoke` on a real Mac** |

## Open


- `crash_handler_posix.cpp` compiles (Linux replica) but has no automated crash test.
- Windows CI Qt is 6.10.3, one minor version behind local vcpkg Qt, until aqtinstall
  supports the 6.11 Windows layout.
- On Windows the log file path uses the narrow code page. Non-Latin user profile paths
  fall back to stderr-only logging.
