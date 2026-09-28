# STATUS.md: Cré

Short and current. Updated 2026-09-28.

## Now

**M1 (viewport, navigation, mesh display): in progress on branch `m1`.** Done: slice 1
(render foundation: RHI, matcap renderer, camera, import by extension, `tr()` + en/ga),
PLY/STL/FBX import, and slice 3 (navigation, hotkeys, preferences):

- Qt-free navigation in `core/scene/navigation.h` (tumble/track/dolly/wheel/ortho/pick
  maths), `core/input/` (JSON navigation schemes Maya/ZBrush/Blender, gesture
  controller, hotkey map with conflicts + JSON import/export), `core/json/` (small
  RFC 8259 reader/writer; no new dependency), CPU ray-mesh pick (`core/mesh/raycast.h`).
- App: `ViewportNavigator` (Qt events -> controller), `HotkeyManager` (every command a
  QAction, persisted to `<AppConfigLocation>/hotkeys.json`), Preferences (Interface +
  Hotkeys pages), Camera panel (FOV, clipping, bookmarks), `cre --smoke-nav`.

Next slices: tablet input, 20 M-poly benchmark.

**M1 started before M0 closed (user exception, 2026-09-27):** M0 criterion 3 still needs
one manual `cre --smoke` on a real Mac. Everything else in M0 passes (below).

## M1 slice 3 evidence (Windows, RTX 3080 Laptop, local, 2026-09-28)

- Debug and release, `/W4 /WX`: 105/105 ctest each, including `cre_smoke_nav` (gpu).
  CI run 36387892710 green on all four jobs (clang-format, Windows, macOS, Linux).
- `cre --smoke-nav tests/data/quad_sphere.obj`: 13 steps through Qt's input pipeline
  and shortcut map; camera checked numerically and every frame read back (tumble,
  track, dolly, wheel, A, Alt+MMB pivot, Num+1, Space, Ctrl+1/tumble/1 restores the
  identical picture, Blender MMB tumble, F).
- Real Windows input (SendInput): Alt+LMB tumble, Alt+RMB dolly, `A` right after an
  Alt release (the menu bar does not take it), Ctrl+, Preferences, Ctrl+Tab, search,
  Enter to rebind Frame All to W, conflict question, Changed status, OK, restart:
  `hotkeys.json` kept it. Tab walks viewport -> FOV -> clips -> bookmarks -> Store;
  Space presses the focused button, not the ortho toggle.

## MUDBOX_PARITY §2 checklist (M1 criterion 2)

| §2 item | Status |
|---|---|
| Alt+LMB tumbles about the focus point; speed as Mudbox | **auto**: focus/distance kept, 0.5°/px, model follows cursor. **User**: feel of the rate |
| Alt+MMB tracks in the screen plane | **auto**: point under the cursor stays under it |
| Alt+RMB dolly, "horizontal in, vertical out" | **auto**: right/up in, left/down out, e-fold per 200 px, never crosses focus. **User**: confirm this reading of the directions and the rate |
| Wheel dollies toward cursor (pref: centre) | **auto**: both modes, 0.9x per notch. **User**: rate |
| `F` frames selected, `A` frames all | **auto** via hotkeys. No selection until M3, so F frames the one object (same as A) |
| Alt+MMB click sets pivot on surface ("Tumble on object") | **auto**: pivot lands on the surface; the view pans to centre it. **User**: compare with Mudbox (it may keep the view still) |
| Ortho presets (numpad / View menu); Space toggles | **auto**: six axes, Num+1/3/7 (Ctrl = opposite), Space |
| Bookmarks Ctrl+1..9 store, 1..9 recall; panel lists them | **auto**: round-trip, identical picture; Camera panel lists 1..9. Not saved with the scene until `.cre` (M6) |
| FOV and clipping editable in camera properties | Camera panel spin boxes; **user**: not covered by an automated test |
| Navigation works outside strokes; Alt mid-stroke ends the stroke | Navigation: yes. Stroke part: **M2** (no strokes exist yet) |
| ZBrush / Blender presets in Preferences > Interface; hotkey table follows | **auto**: scheme parsing/matching, Blender MMB tumble in smoke; table rows follow the chosen scheme |

## M1 acceptance checklist (PRD §6)

| # | Criterion | Status |
|---|---|---|
| 1 | 20 M-poly OBJ ≥ 30 fps on RTX 4060 / M2, matcap | not yet measured (benchmark slice); 5 M at vsync 60 fps on RTX 3080 |
| 2 | Navigation checklist (MUDBOX_PARITY §2) | automated items pass (table above); needs the user's side-by-side feel check |
| 3 | Tablet pressure 0–1 (Wacom, Apple Pencil-class) | not started |
| 4 | Hotkeys remappable and persisted | **pass**: remap, conflicts, import/export, persisted and reloaded (unit + real input) |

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

- §2 feel check with Mudbox side by side: tumble 0.5°/px, dolly direction and rate,
  wheel 0.9x/notch, pivot click recentring (all in `NavigationSettings` / `focusOnPoint`).
- Irish (`cre_ga.ts`): the new navigation, hotkey and preferences strings are
  untranslated (lupdate marks them unfinished).
- Hotkey table selection colour in the Windows 11 style is faint; contrast not measured.

- macOS manual `cre --smoke` / `--smoke-render` on a real Mac (M0 #3).
- Mesh import runs on the UI thread (a 5 M-triangle OBJ blocks for about 2 s).
- Frames render on the UI thread through `QVulkanWindow` (ARCHITECTURE §7 plans a
  render thread).
- `crash_handler_posix.cpp` has no automated crash test.
- Windows log path uses the narrow code page (non-Latin profiles log to stderr only).
