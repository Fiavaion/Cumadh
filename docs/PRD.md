# PRD.md — Cumadh

**Status:** Draft v0.1 · **Owner:** Mark · **Codename:** Cumadh (Irish: shaping; called Cré, clay, until 2026-11-25)
**Licence:** Apache-2.0 · **Repo:** public GitHub

This document is authoritative. Claude Code works milestone by milestone against it.
Acceptance criteria are testable; a milestone is done when every "must" passes on
Windows and the macOS build is green.

---

## 1. Vision

A free, open-source digital sculpting application that replaces the discontinued
Autodesk Mudbox for art and design students, adds the two ZBrush features students
most need (quad remeshing and automatic UVs), and then grows into a platform for
workflows ZBrush does not offer. Long-term aim: break ZBrush's effective monopoly on
professional sculpting with a tool that is teachable, scriptable and free.

## 2. Users

| Persona | Needs |
|---|---|
| Student (primary) | Learns sculpting in a lab; needs Maya-consistent navigation, obvious UI, cannot pay subscriptions, must be able to install at home on Mac or PC |
| Technician / lecturer | Deploys via golden image; needs silent install, no licence server, stable file format across versions |
| Mudbox refugee | Wants their muscle memory and their `.mud` workflows (layers, stamps, map extraction) back |
| ZBrush user | Wants ZRemesher/UV Master-class results without ZBrush's UI |
| Contributor | Wants a readable C++ codebase with clear module boundaries |

## 3. Scope

### 3.1 MVP (M0–M6) = Mudbox final-release parity + remesh + auto UV
Everything in `MUDBOX_PARITY.md` marked **must**, plus:
- Quad remesher with target polycount, adaptive density, symmetry, guide curves.
- Automatic UV unwrap with protect/attract painting, seam painting, symmetry, packing.

### 3.2 Post-MVP (M7+) — see §8 Roadmap
Surface flow curves, AI-assisted features, Python API, USD, DynaMesh-class voxel remesh,
polygroups, boolean ops.

### 3.3 Out of scope (permanently or until reconsidered)
Rendering beyond viewport (no path tracer), animation, rigging, retopology by manual
poly drawing (ZBrush ZModeler-style), VR, mobile.

## 4. Binding design decisions

| # | Decision | Rationale |
|---|---|---|
| D1 | Windows is the primary development and debug platform | Target fleet is Windows 11; widest tablet/GPU variety to test; the harder platform to package, so solve it first |
| D2 | macOS and Linux CI builds from the first commit | Prevents platform-specific code creeping into core; Mac port is a build job, not a project |
| D3 | Vulkan 1.3 via in-house RHI; MoltenVK on macOS; never Metal/DX/GL directly | One renderer, fully open, best tooling; keeps compute path open |
| D4 | C++20 core with no Qt/Vulkan dependencies | Testable, bindable to Python later, embeddable by other tools |
| D5 | Qt 6 for UI | Docking, tablet, HiDPI, i18n on all OSes; team knows Qt |
| D6 | OpenSubdiv for multires; QuadriFlow for remesh; xatlas for UV | Do not reinvent solved problems; all permissively licensed |
| D7 | Layers store offsets in the tangent frame of the level below | Mudbox layer semantics; layers survive lower-level edits |
| D8 | Maya-style navigation (Alt+LMB tumble, Alt+MMB track, Alt+RMB dolly) is the default and non-negotiable; ZBrush and Blender schemes are selectable presets | Consistency with Maya/Mudbox pipeline students already use |
| D9 | CPU brush evaluation first; GPU compute later | Deterministic golden-image tests; simpler debugging |
| D10 | No GPL dependencies; Cumadh is Apache-2.0 | Studios and students may embed and fork freely |
| D11 | Versioned `.cumadh` project format from v1; never break backward reads | Lab deployments span years |
| D12 | Behavioural parity with Mudbox is specified from manuals and use only; no binary reverse-engineering, no copied assets | Legal hygiene |

## 5. Non-functional requirements

- **Performance:** 30 fps viewport at 20 M polys on an RTX 4060-class GPU and Apple
  M2; brush latency ≤ 16 ms at 5 M polys on the active level.
  **Tolerance (user decision 2026-11-27):** every timing target in this document (frame
  rate, latency, duration) counts as met when the measured figure is within 10 % of it.
- **Memory:** ≤ 1.5× Mudbox for equivalent scene (measure once M2 exists).
- **Startup:** < 3 s cold on lab SSD.
- **Install:** MSI (silent-install capable), signed/notarised `.dmg`, AppImage.
  No licence server, no telemetry, no network required.
- **Stability:** autosave every N minutes (default 5); crash recovery of last autosave.
- **Accessibility:** all commands reachable by keyboard; hotkeys fully remappable.
- **i18n:** strings externalised from M1; English + Irish first.

## 6. Milestones

Each milestone lists **Deliverables**, **Acceptance criteria (must / should)**, and
**Exit checks**. Sizes are relative (S/M/L/XL).

### M0 — Foundation (S)
**Deliverables**
- Repo skeleton per `CLAUDE.md`; CMake + vcpkg; presets for all three platforms.
- CI (GitHub Actions): build + test matrix (Windows MSVC, macOS clang, Linux gcc).
- `core/math`, `core/mesh` (indexed mesh + adjacency), OBJ read/write, Catch2 harness.
- Qt main window with an empty Vulkan viewport that clears to a colour on all three OSes.
- Logging, crash handler stub, `docs/STATUS.md`.

**Acceptance — must**
- [ ] `cmake --preset windows-msvc-debug && cmake --build` succeeds; same for mac/linux in CI.
- [ ] OBJ round-trip test on a 1 M-vertex mesh preserves positions bit-exactly.
- [ ] Viewport shows a Vulkan-cleared surface on Windows, macOS (MoltenVK) and Linux.
- [ ] clang-format check passes in CI.

### M1 — Viewport, navigation, mesh display (M)
**Deliverables**
- Renderer: load mesh, per-vertex normals, matcap shading, wireframe overlay, grid,
  ground plane, camera.
- Maya navigation (D8) with the exact Mudbox feel (see `MUDBOX_PARITY.md` §2):
  tumble about focus point, track, dolly, `F` frame selected, `A` frame all,
  camera bookmarks (1–9), orthographic views, tumble-on-object option.
- Alternative navigation presets (ZBrush, Blender) as data-driven bindings.
- Tablet input: `QTabletEvent` pressure/tilt logged and visualised.
- Hotkey system + preferences dialog (remap, import/export).
- Import OBJ, PLY, STL, FBX (ufbx).

**Acceptance — must**
- [ ] 20 M-poly OBJ renders at ≥ 30 fps on RTX 4060 / M2 in matcap mode.
- [ ] All navigation behaviours in `MUDBOX_PARITY.md` §2 pass the checklist.
- [ ] Tablet pressure reported 0–1 on Wacom (Windows Ink + Wintab) and Apple Pencil-class devices on Mac.
- [ ] Hotkeys remappable and persisted.

### M2 — Multires + sculpt engine core (L)
**Deliverables**
- OpenSubdiv integration: add/delete level, step up/down (`Page Up/Down`), max level
  guard with memory estimate.
- BVH over base faces with per-node dirty flags; partial GPU buffer updates.
- Stroke pipeline (RESEARCH §3.2) on a worker thread.
- Brushes: **Sculpt, Smooth, Grab, Pinch, Flatten, Foamy, Wax, Bulge, Amplify,
  Scrape, Fill, Knife, Smear, Spray, Repeat, Imprint, Contrast** with Mudbox default
  parameters (`MUDBOX_PARITY.md` §3).
- Falloff curve editor (spline, ≤ 8 points, presets) driving all brushes (§4).
- Symmetry: X/Y/Z world, local, tangent, topological.
- Undo/redo with level-aware history; memory-capped.
- Steady stroke, spacing, stroke smoothing, size/strength on pressure with mapping curves.

**Acceptance — must**
- [ ] Each brush has a golden-image test: fixed stroke on a fixed sphere at level 3 matches reference within tolerance.
- [ ] Brush latency ≤ 16 ms at 5 M polys on active level (measured, CI-reported on Windows).
- [ ] Subdivide a 10 k-quad base to level 6 (≈ 41 M) without exceeding the memory estimate by > 10 %.
- [ ] Undo of 200 strokes restores mesh bit-exactly.
- [ ] Editing level 2 then stepping to level 5 shows the edit propagated as Mudbox does (smooth propagation, detail preserved).

**Acceptance — should**
- [ ] Topological symmetry works on a mirrored-but-asymmetric-UV head mesh.

### M3 — Sculpt layers, masking, stamps and stencils (M)
**Deliverables**
- Sculpt layers per level: create, delete, duplicate, merge, opacity, mute, lock,
  per-level layer stacks; offsets stored per D7.
- Freeze (mask) painting, invert, clear, freeze by curvature/level border; freeze
  affects all brushes.
- Stamps: image alphas with rotation, randomise, spacing; stamp library panel.
- Stencils: screen-space projected image, move/rotate/scale with hotkeys, opacity,
  invert; stencil library panel.
- Brush presets: save/load/export as JSON; default library matching Mudbox names.

**Acceptance — must**
- [ ] Layer stack of 10 layers at level 5 on a 5 M mesh: toggling visibility < 100 ms.
- [ ] Editing level 1 with a layer at level 5 preserves the layer's detail (visual + numeric test).
- [ ] Frozen vertices move 0.0 under any brush.
- [ ] Stamp/stencil behaviours in `MUDBOX_PARITY.md` §5 pass checklist.

### M4 — Paint, materials, map extraction (L)
**Deliverables**
- Texture painting: diffuse/specular/gloss/bump/normal/reflection/emissive channels,
  paint layers with blend modes and opacity, projection brush, clone, dry brush,
  airbrush; paint uses same stroke pipeline and falloff curves.
- UV-based painting at 4 k / 8 k; UDIM aware. Ptex painting (**should**).
- Materials: Mudbox-style material panel; PBR lit viewport mode; lights (3 point +
  IBL); image-based lighting from EXR.
- **Map extraction** (`MUDBOX_PARITY.md` §6): normal (tangent/object), displacement,
  **vector displacement (absolute tangent, tangent, object, world)**, AO, cavity;
  source/target level or separate target mesh; search distance, supersampling,
  padding, UDIM output; EXR/TIFF/PNG.
- Export OBJ/FBX with maps; export layer stack flattened or per layer.

**Acceptance — must**
- [ ] Vector displacement map extracted from a known test asset, applied in Blender (Cycles) and Maya (Arnold) with absolute-tangent settings, reproduces the high-res surface within 0.5 % of bounding-box diagonal (golden assets in `tests/assets/vdm/`).
- [ ] Normal map matches a reference bake (xNormal/Blender) within LSB tolerance after MikkTSpace alignment.
- [ ] 8 k paint stroke latency ≤ 32 ms.
- [ ] Paint layers survive `.cumadh` save/load bit-exactly.

### M5 — Remesh and auto UV (L)
**Deliverables**
- QuadriFlow integration: target polycount, adaptive density, preserve sharp edges,
  symmetry, keep-freeze-as-boundary.
- Guide curves painted on surface → orientation-field constraints (Instant Meshes
  method); curve density influence.
- Project multires detail from old mesh onto new remeshed base (reprojection).
- xatlas integration: auto unwrap, protect/attract painting, seam painting, symmetry
  unwrap, packing with margin, UDIM distribution, UV editor view (view-only in MVP).
- Decimation (quadric) for export.

**Acceptance — must**
- [ ] Remesh of a 2 M-tri scan to 20 k quads completes < 30 s; output ≥ 98 % quads; no non-manifold edges.
- [ ] Guide curves visibly steer edge flow on the test head (loops around eyes/mouth) — visual golden test with reviewer sign-off.
- [ ] Reprojected detail after remesh differs from source by < 0.2 % bbox diagonal.
- [ ] Auto UV of test head: zero overlapping charts, stretch metric within xatlas defaults, symmetric halves mirrored when symmetry is on.

### M6 — Project format, polish, packaging, release 1.0 (M)
**Deliverables**
- `.cumadh` project format (RESEARCH §3.9) with versioned schema and migration hook.
- Autosave + crash recovery. Preferences: tablet API choice, colour theme, units.
- Full hotkey parity table with Mudbox (`MUDBOX_PARITY.md` §8).
- Installers: signed MSI, notarised DMG, AppImage. Silent-install docs for lab.
- User docs (mdBook or similar), first-run tutorial scene.
- `.mud` import: **should** (evaluate feasibility from public format knowledge only;
  if not feasible, document an OBJ + layer-export migration path).

**Acceptance — must**
- [ ] Fresh Windows 11 lab image: silent install, launch, sculpt, save, reopen — scripted smoke test.
- [ ] macOS notarisation passes; app launches on Apple Silicon and Intel.
- [ ] Every "must" from M0–M5 still passes (full regression).
- [ ] A student who knows Mudbox completes the tutorial scene without documentation (usability test, n ≥ 3).

## 7. Testing strategy

- **Unit:** Catch2 for every core module.
- **Golden-image:** brush strokes, map extraction, remesh, UV — reference outputs
  in `tests/golden/`, regenerated only via `tools/regen_golden.py` with a reviewed diff.
- **Performance:** benchmark binary reporting fps/latency in CI (Windows self-hosted
  runner with a real GPU; other platforms compile-only).
- **Platform:** smoke tests on all three OSes per milestone.
- **Usability:** lab sessions at end of M3, M5, M6.

## 8. Roadmap beyond MVP (not binding; re-planned after 1.0)

| Phase | Theme | Candidates |
|---|---|---|
| M7 | Topology tools | Polygroups, DynaMesh-class voxel remesh (OpenVDB), Live Boolean |
| M8 | Surface flow curves | Paint curves on surface that define directional fields; drive remesh flow, texture/pattern generation (scales, fur, fabric weave), displacement stamping along flow, hair guides |
| M9 | Scripting | Python API (pybind11), macro recorder, plugin manager |
| M10 | AI-assisted | Local-only (Ollama / ONNX Runtime, no cloud): text-to-base-mesh, sketch-to-form, auto-retopology hints, material suggestion, symmetry repair, detail synthesis (learned stamps), text-to-tileable-texture via a user-run local ComfyUI (Cumadh as an HTTP API client; never bundles ComfyUI, nodes or model weights; see RESEARCH §3.10). Must degrade gracefully without a GPU |
| M11 | Pipeline | USD import/export, Substance/Mari material interchange, Blender bridge add-on |
| M12 | Collaboration/teaching | Stroke replay, lesson mode, class asset sharing via NAS |

## 9. Risks

| Risk | Mitigation |
|---|---|
| Vector displacement correctness | Golden assets validated in Blender and Maya from M4; treat as release blocker |
| Viewport performance on Intel/Apple GPUs | Benchmark on lab hardware from M1; partial updates are non-optional |
| Scope creep toward ZBrush's whole feature set | MVP is Mudbox parity + two features; everything else is M7+ |
| MoltenVK feature gaps | Restrict to Vulkan 1.3 core + widely supported extensions; test on Mac in CI |
| QuadriFlow guide-curve integration is research-grade | Ship without guides first (M5 "must" excludes guides if it slips), guides as follow-up |
| Contributor onboarding | `CLAUDE.md` + this PRD + `ARCHITECTURE.md` are kept current; STATUS.md is short |
