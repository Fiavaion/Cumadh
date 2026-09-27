# STATUS.md: Cré

Short and current. Updated 2026-09-27.

## Now

**M1 (viewport, navigation, mesh display): in progress on branch `m1`.** Slice 1, the
render foundation, is in: Vulkan RHI (`src/gpu`), renderer (`src/render`: matcap,
wireframe, grid, ground plane, 4x MSAA), camera model (`core/scene/camera.h`),
per-vertex normals, File > Import by extension (`io/import.h`), View toggles, `tr()` +
English/Irish `.ts` files, and `cre --smoke-render <mesh>`. Next slices: Maya
navigation on the camera API, hotkey system + preferences, tablet input, other import
formats (PLY/STL/FBX, in progress in parallel), 20 M-poly benchmark.

**M1 started before M0 closed (user exception, 2026-09-27):** M0 criterion 3 still needs
one manual `cre --smoke` on a real Mac. Everything else in M0 passes (below).

## M1 slice 1 evidence (Windows, RTX 3080 Laptop, local)

- Debug and release build with `/W4 /WX`; all ctest pass, including `cre_smoke_render`
  (label `gpu`): matcap shading, wireframe and ground verified by frame readback.
- 5.12 M-triangle OBJ (generated torus, 152 MB): read 2.0 s, GPU upload 0.4 s
  (156 MiB of buffers), 60 fps with vsync (release).
- Validation layer (SDK 1.4.357) on in debug runs: 0 errors from Cré. Qt's own
  `QVulkanWindow` trips `VUID-vkQueueSubmit-pSignalSemaphores-00067` intermittently
  (LESSON-BUG-002); it is logged as a warning, not counted.
- Screenshots checked by eye: matcap, wireframe (W), grid (G) off, orthographic, Irish UI.

## M1 acceptance checklist (PRD §6)

| # | Criterion | Status |
|---|---|---|
| 1 | 20 M-poly OBJ ≥ 30 fps on RTX 4060 / M2, matcap | not yet measured (benchmark slice); 5 M at vsync 60 fps on RTX 3080 |
| 2 | Navigation checklist (MUDBOX_PARITY §2) | not started (navigation slice) |
| 3 | Tablet pressure 0–1 (Wacom, Apple Pencil-class) | not started |
| 4 | Hotkeys remappable and persisted | not started; W/G/Ctrl+I are QActions with stable object names for the hotkey system |

## M0 acceptance checklist (PRD §6)

| # | Criterion | Status |
|---|---|---|
| 1 | Preset builds on Windows; mac/linux in CI | **pass** |
| 2 | 1 M-vertex OBJ round trip bit-exact | **pass** |
| 3 | Vulkan-cleared viewport on Windows, macOS, Linux | Windows, Linux **pass**; macOS **needs a manual run on a real Mac** |
| 4 | clang-format check in CI | **pass** |

## Decisions

- **Qt:** vcpkg locally and on macOS CI (release-only overlay triplet), official prebuilt
  on Windows (6.10.3) and Linux (6.11.2) CI; `find_package(Qt6 6.7 …)` is the floor.
  The `qt` feature now includes `qttools[linguist]`, which also turns on qtbase
  `network`/`png` (LESSON-BUILD-003). Prebuilt Qt ships the Linguist tools.
- **Vulkan:** headers from vcpkg; the loader comes from the driver via Qt, never linked.
  The RHI loads function pointers from Qt's `vkGetInstanceProcAddr` (ADR-005). Debug
  builds enable the Khronos validation layer when installed and `--smoke*` fail on its
  errors.
- **Shaders:** GLSL in `shaders/`, compiled by vcpkg's `glslc` (host tool) and embedded.
- **Dynamic triplets** so Qt is LGPL-dynamic. Warnings are errors on Cré targets.
- **macOS MoltenVK:** `brew install molten-vk`; untried on a real Mac.

## Smoke tests by platform

| Platform | CI runs `--smoke` / `--smoke-render`? | Why |
|---|---|---|
| Linux | yes | Mesa lavapipe under `xvfb-run` |
| Windows | no (`-LE gpu`) | no GPU on GitHub runners; run locally |
| macOS | no (`-LE gpu`) | no usable Metal device for MoltenVK on runners |

## Open

- macOS manual `cre --smoke` / `--smoke-render` on a real Mac (M0 #3).
- Mesh import runs on the UI thread (a 5 M-triangle OBJ blocks for about 2 s).
- Frames render on the UI thread through `QVulkanWindow` (ARCHITECTURE §7 plans a
  render thread).
- `crash_handler_posix.cpp` has no automated crash test.
- Windows log path uses the narrow code page (non-Latin profiles log to stderr only).
