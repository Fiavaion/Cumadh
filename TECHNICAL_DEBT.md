# Technical Debt Tracker

> Zero-tolerance project: this file should normally be near-empty. It exists to make any
> accepted deferral **visible and costed**, not to make debt routine. Core/foundation
> work is never deferred — it compounds 4–7× to fix later. `/start` reads this file and
> halts new feature work if any critical item is open.

## Active debt

| ID | Item | Deferred | Owner | Est. cost to fix | Impact | Critical path? |
|----|------|----------|-------|------------------|--------|----------------|
| TD-001 | Mesh import runs on the UI thread (`MainWindow::importMeshFile`): a 20 M-triangle OBJ freezes the window for about 4.8 s, with no progress or cancel. Since multi-object import (2026-09-28) the optional combine step (`cre::combineObjects`) also runs there, and every object is uploaded in one render-thread job the UI thread waits for. Closing the window during a start-up upload now stops between objects (2026-09-29), but one large object still uploads to the end (3 M triangles: about 5.5 s in debug); splitting a single object's upload into chunks belongs with M2's partial uploads. Subdivision levels (M2 slice 1, 2026-09-29) do not add to this: they build on a worker thread and upload in a render-thread job the UI does not wait for, but the viewport draws no frames while a level uploads (0.2 s for 3.1 M triangles in release, about 5 s estimated for a 41 M-quad level). Since the BVH slice (2026-09-30, ADR-009) import also orders the base's faces for its BVH on the UI thread (a generated 20 M-triangle torus: load 0.33 s -> 1.6 s, of which 1.4 s is the BVH on 16 threads) and uploads in slot order (1.11 s -> 1.64 s). Sculpting itself never re-uploads: dabs are patched per BVH leaf | 2026-09-28 (M1 review) | M2 | 1–2 d now (import on a worker, progress + cancel, hand the mesh to the UI thread); ~2× later once M2's stroke worker and undo also own the mesh | Students importing large scans see "Not responding"; Windows may offer to kill Cré | No: M2's job/worker infrastructure is the natural home, and nothing yet depends on synchronous import |
| TD-003 | No automated test of the crash handler (`platform/crash_handler*.cpp`): a crash writing its report is only checked by hand | 2026-09-28 (M1 review) | M6 | 0.5–1 d (a `--crash-test` switch that faults on purpose, run by ctest per platform, checks the report file) | A broken handler goes unnoticed until a student's crash leaves no report; M6 crash recovery builds on it | No, until M6 |
| TD-004 | Error strings from `core` and `io` (import errors, hotkey and scheme file errors) are English `std::string`s shown verbatim, so the Irish UI shows English messages | 2026-09-28 (M1 review) | M2 | 1–2 d now (error codes + arguments in core, `tr()` mapping in `src/app`); every new reader or setting adds more strings to convert | Breaks PRD §5 "strings externalised" for error messages in the Irish locale | No, but cost compounds with each new error path |
| TD-006 | BVH leaves are never smaller than one base face (ADR-009): ownership, slots and face runs are per base face. On a dense level of a light base a leaf holds all of a base face's descendants (4096 quads at level 6, 65 536 for a cube's face at level 8), and a dab's patch and normals work on whole leaves: at 40 M faces a 2 %-radius dab moves 29 k vertices but patches 139 k, and its CPU edit plus upload is 20.4 ms p50 / 26.8 ms p95, over PRD §5's 16 ms (which the PRD sets at 5 M, where it is 5.7 / 6.1-8.3 ms) | 2026-09-30 (BVH slice); re-owned 2026-09-30 (M2 review F11) | M3, first slice, before sculpt layers (a layer adds per-leaf work to every dab, and M3's stamps and brush tuning run on dense levels) | 1-2 d now: split a base face's run into its level-1 children (quadrants) or deeper as the level's faces require, with ownership by (base face, quadrant), which keeps slot ranges contiguous; or recompute normals only within one ring of the moved vertices, keeping a normals mirror (12 bytes per vertex). About 2x later, once undo records and the stroke worker depend on leaf ids | Dabs on levels above about 20 M faces miss the 16 ms budget; small bases subdivided very far (cubes, spheres) have coarse leaves at every dense level | No for M2's 5 M criterion; yes before brushes are tuned on 40 M-face levels |
| TD-005 | The far clip plane is reachable by zooming out: framing sets far = 1000 × the model radius, and 56 wheel notches out (0.9× per notch) put the model beyond it, so it disappears | 2026-09-28 (M1 review) | M2 | 0.5 d (derive near/far from the distance on every dolly, or clamp the dolly); 1 d later once sculpting views depend on it | A user who scrolls far out loses the model until they press A or F | No |

## Deferral decision (fill in before accepting any deferral)

- **Item:** <what>
- **Is it core / user-facing / a foundation others build on?** If yes → **do not defer.**
- **Features that will be built on top:** <0–1 low risk · 2–5 document · 5+ high risk>
- **Cost now vs later:** <Nh now> vs <~Nh × (1 + 0.5 × phases_on_top) later>
- **Justification & mitigation:** <why, and how the risk is contained>

## Resolved debt (evidence required — never "tests pass" alone)

| ID | Resolved | Evidence (fix + verified-working check + no TODO left) |
|----|----------|--------------------------------------------------------|
| TD-007 | 2026-09-30 | `LevelController::editActiveLevel` now takes the vertices and positions a scripted edit wants, records their old values with a `StrokeRecorder`, writes them through `setPositions` and pushes the delta on the `UndoStack` (commit "app: record the multires smoke's scripted edits on the undo history"), so no path writes a level outside the undo system. Seen working: `cre --smoke-multires` passes (debug) with its level-5 ripples and level-2 bump made this way, and now checks the level-2 edit is the top "sculpt" command on the history. No TODO left in the area |
| TD-002 | 2026-09-28 | ADR-006: the viewport is a plain `QWindow`; `app/viewport/render_thread.h` owns the device, swapchain (`gpu/swapchain.h`), command buffers and renderer and draws on its own thread; uploads and benchmark work are jobs posted to it. Seen working: debug and release 132/132 ctest (all gpu smoke tests, validation layer on, 0 errors); the real app (scratch profile) imported quad_sphere.obj and a 5 M-triangle torus, tumbled, resized, minimised, restored and closed with exit 0 and no validation errors; `--bench-render` 20 M triangles on the laptop panel: 163.7 fps on screen, 280.5 off screen, UI-thread timer lateness p95 11.2 -> 0.9 ms (max 23.5 -> 2.2 ms), and the off-screen phase no longer blocks the UI (1.05 s -> p95 0.8 ms). No TODO left in the area |

<!-- A debt item is RESOLVED only with: the fix, a verified-working check (seen running
or user-confirmed), and no TODO/FIXME left in the area. Green tests are not sufficient —
across past projects tests passed while the real feature was broken. -->
