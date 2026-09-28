# Technical Debt Tracker

> Zero-tolerance project: this file should normally be near-empty. It exists to make any
> accepted deferral **visible and costed**, not to make debt routine. Core/foundation
> work is never deferred — it compounds 4–7× to fix later. `/start` reads this file and
> halts new feature work if any critical item is open.

## Active debt

| ID | Item | Deferred | Owner | Est. cost to fix | Impact | Critical path? |
|----|------|----------|-------|------------------|--------|----------------|
| TD-001 | Mesh import runs on the UI thread (`MainWindow::importMeshFile`): a 20 M-triangle OBJ freezes the window for about 4.8 s, with no progress or cancel | 2026-09-28 (M1 review) | M2 | 1–2 d now (import on a worker, progress + cancel, hand the mesh to the UI thread); ~2× later once M2's stroke worker and undo also own the mesh | Students importing large scans see "Not responding"; Windows may offer to kill Cré | No: M2's job/worker infrastructure is the natural home, and nothing yet depends on synchronous import |
| TD-002 | Frames render on the UI thread through `QVulkanWindow`, where ARCHITECTURE §7 plans a render thread (`GpuUploader` feeding partial buffer updates) | 2026-09-28 (M1 review) | M2 | 3–5 d now (ADR-005 confines it to `src/app/viewport`); grows with every M2 feature that assumes UI-thread uploads | UI work (docks, dialogs) and rendering stall each other; M2's ≤ 16 ms brush latency at 5 M polys needs uploads off the UI thread | **Yes for M2**: decide before the stroke pipeline is built on top |
| TD-003 | No automated test of the crash handler (`platform/crash_handler*.cpp`): a crash writing its report is only checked by hand | 2026-09-28 (M1 review) | M6 | 0.5–1 d (a `--crash-test` switch that faults on purpose, run by ctest per platform, checks the report file) | A broken handler goes unnoticed until a student's crash leaves no report; M6 crash recovery builds on it | No, until M6 |
| TD-004 | Error strings from `core` and `io` (import errors, hotkey and scheme file errors) are English `std::string`s shown verbatim, so the Irish UI shows English messages | 2026-09-28 (M1 review) | M2 | 1–2 d now (error codes + arguments in core, `tr()` mapping in `src/app`); every new reader or setting adds more strings to convert | Breaks PRD §5 "strings externalised" for error messages in the Irish locale | No, but cost compounds with each new error path |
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
| | | |

<!-- A debt item is RESOLVED only with: the fix, a verified-working check (seen running
or user-confirmed), and no TODO/FIXME left in the area. Green tests are not sufficient —
across past projects tests passed while the real feature was broken. -->
