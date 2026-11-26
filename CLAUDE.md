# CLAUDE.md — Cumadh

Cumadh is a from-scratch, free and open-source digital sculpting application. The MVP is
feature parity with the final release of Autodesk Mudbox (2025), plus a quad remesher
(ZRemesher-class) and automatic UV unwrapping (UV Master-class). Post-MVP it grows
toward challenging ZBrush with new workflows (surface flow curves, AI-assisted features).

Target users: art & design students on a managed Windows 11 lab fleet, plus Mac users.
Primary dev/debug platform: Windows. Mac and Linux are first-class build targets from day one.

## Read these before starting any task

1. `docs/PRD.md` — milestones M0–M6, acceptance criteria, binding decisions. **Authoritative.**
2. `docs/ARCHITECTURE.md` — module layout, data model, threading, rendering.
3. `docs/MUDBOX_PARITY.md` — the behavioural spec for what "Mudbox parity" means.
4. `docs/RESEARCH.md` — why the stack is what it is; library survey.

If a task conflicts with the PRD, stop and say so rather than silently deviating.

## Stack (binding — see PRD §Decisions for rationale)

- **Language:** C++20. Core is platform-agnostic; no OS APIs outside `platform/`.
- **Build:** CMake ≥ 3.28 + vcpkg manifest mode. Presets in `CMakePresets.json`
  (`windows-msvc`, `macos-clang`, `linux-gcc`, each with `-debug`/`-release`).
- **GPU:** Vulkan 1.3 via a thin RHI in `src/gpu/`. macOS through MoltenVK. Never call
  Metal, DirectX or OpenGL directly.
- **UI:** Qt 6.7+ (Widgets for panels/docks, `QVulkanWindow`-style viewport). Tablet
  input via `QTabletEvent`.
- **Subdivision:** Pixar OpenSubdiv 3.6 (Catmull-Clark, multires levels).
- **Remesh:** QuadriFlow (vendored, BSD-3-Clause-LBNL). Instant Meshes as fallback/reference.
- **UV:** xatlas (MIT).
- **Ptex:** Disney Ptex for UV-less paint.
- **Mesh I/O:** OBJ (own writer), FBX via ufbx (read) + OpenFBX/Assimp evaluation, USD
  via OpenUSD (post-MVP), PLY/STL via own code.
- **Images:** OpenImageIO for EXR/TIFF/PNG/PSD.
- **Tests:** Catch2. Every core module has unit tests; brush maths has golden-image tests.
- **Formatting:** clang-format (config in repo). Run before committing.

## Repo layout

```
cumadh/
  CMakeLists.txt  CMakePresets.json  vcpkg.json
  src/
    core/        mesh, topology, multires, layers, undo, math   (no Qt, no Vulkan)
    sculpt/      brushes, falloff curves, stamps, stencils, symmetry, masking
    paint/       texture painting, ptex, layers
    bake/        displacement / vector displacement / normal / AO extraction
    remesh/      QuadriFlow wrapper, decimation, guide curves
    uv/          xatlas wrapper, seam tools, packing
    gpu/         Vulkan RHI, shaders (GLSL → SPIR-V via glslc at build)
    render/      viewport renderer, materials, lights, picking
    app/         Qt UI: main window, docks, viewport widget, preferences, hotkeys
    io/          file formats, project (.cumadh) format
    platform/    the ONLY place OS-specific code may live
  shaders/       GLSL sources
  tests/         mirrors src/
  docs/          this documentation
  tools/         scripts (asset conversion, golden-image regeneration)
```

## Coding rules

- Core (`src/core`, `src/sculpt`, `src/bake`, `src/remesh`, `src/uv`) must compile
  without Qt or Vulkan. Enforced by separate CMake targets; do not add those deps.
- All mesh edits go through the undo system (`core/undo`). No direct vertex writes from UI.
- Brush strokes are sampled on a worker thread; the UI thread only records input events.
- Every user-visible behaviour that mirrors Mudbox must cite the section of
  `docs/MUDBOX_PARITY.md` it implements, in a comment.
- No feature flags for platform differences in core. Platform differences live in
  `platform/` behind interfaces.
- Prefer explicit over clever. This is a teaching codebase as much as a product.
- Licences: only MIT / BSD / Apache-2 / MPL-2 / LGPL (dynamically linked) dependencies.
  GPL is not acceptable (we want studios and students to embed and fork freely).
  Cumadh itself is Apache-2.0.

## Workflow with Claude Code

- Work milestone by milestone as defined in `docs/PRD.md`. Do not start M(n+1) work
  until M(n) acceptance criteria pass.
- Start each session by reading the milestone's checklist in `docs/PRD.md` and the
  open items in `docs/STATUS.md` (create it if absent; keep it short and current).
- When adding a dependency, add it to `vcpkg.json`, note licence in `docs/RESEARCH.md`
  §Licences, and verify all three presets still configure.
- Commit messages: `area: short imperative summary` (e.g. `sculpt: add Wax brush falloff`).
- Before declaring a milestone done, run the full test suite on Windows and confirm the
  macOS CI job is green.

## Things to avoid

- Reimplementing what OpenSubdiv / QuadriFlow / xatlas already do well.
- Copying any Autodesk or Maxon code, assets, icons, shaders or documentation text.
  Behavioural parity is the goal; reverse-engineering binaries is not.
- Putting rendering code in `core`, or UI state in `sculpt`.
- Large monolithic files. Split at ~800 lines.

# Success Metric

On a fresh Windows 11 lab image, a student can silently install Cumadh, launch it, import
a mesh, sculpt with a tablet, save a `.cumadh` project and reopen it intact (PRD §6 M6
smoke test). That is the gate, not feature count or coverage %.

Until M6, each milestone's PRD §6 **must**-list is the interim gate — a milestone is
not done until every "must" passes on Windows and the macOS build is green.

Scope is frozen to PRD §3.1 M0–M6 (Mudbox parity + quad remesh + auto UV). M7+ (PRD §8)
is explicitly deferred — do not pull any of it forward.

**Dependency freeze:** add a dependency only when an in-scope milestone needs it right
now, and confirm with the user first, in addition to the existing `vcpkg.json` +
`docs/RESEARCH.md` §Licences workflow above.

# Working Posture

Balanced risk: larger changes are fine with a clear plan and checkpoints, taken one
milestone slice at a time and verified before moving to the next (matches "Work
milestone by milestone" above). Highly autonomous: run agreed milestone work end to
end, including build, test and commit.

**Ask before:** pushing to the remote, adding a dependency, deviating from the PRD, or
touching anything listed under Change Boundaries.

# Change Boundaries

No edit without explicit approval:

- `.github/` (CI).
- `vcpkg.json` — the `builtin-baseline` field and the dependency list.
- `docs/PRD.md`.
- `LICENSE`.

**Surgical scope:** for a change to an existing module, edit only that module and its
direct tests — do not touch shared/common code unless a failing test proves you must.

# Testing

- Configure: `cmake --preset windows-msvc-debug` (requires `VCPKG_ROOT=D:\vcpkg` on
  this machine).
- Build: `cmake --build --preset windows-msvc-debug`.
- Test: `ctest --preset windows-msvc-debug`.
- Scope a run: `ctest --preset windows-msvc-debug -R <regex>`.
- Tests labelled `gpu` (e.g. `cumadh_smoke`, running `cumadh --smoke` for the Vulkan clear
  check) need a real GPU; excluded on GitHub Windows/macOS runners.
- Format check: `python tools/check_format.py`.
- **Green tests are not done.** A viewport, brush, or any visually-observable change is
  verified by running the app and looking at it, not by test output alone.

## Verification tiers (user decision 2026-10-03: avoid repeated full-matrix runs)

- **Every slice:** one Windows configuration, build, full `ctest` once; a regression
  test for each bug fixed. No mutation runs, extra platforms or benchmarks unless the
  slice touches a PRD performance criterion.
- **Hard-to-reverse design (threading, file format, GPU pipeline):** one focused review
  of that change when it lands.
- **End of milestone:** one fresh-context review; fix blockers only (crash, data loss,
  security, a failed PRD must). Everything else goes to the TECHNICAL_DEBT.md backlog.
- **Final regression pass (M6):** mutation testing, every platform, every benchmark,
  real-app and accessibility checks, and the backlog.
- CI runs the platform matrix; local Linux/clang checks only while CI is unavailable.

# Continuity

- `docs/STATUS.md` — the restart package: what works, what's broken, next tasks,
  blockers. Rewritten at session end.
- `notes/lessons.md` — the lessons ledger. Tag insights inline as
  `LESSON-{ARCH|BUG|PERF|API|UI|TEST|BUILD}-NNN` where they occur; capture as they
  happen, not retrospectively.
- `TECHNICAL_DEBT.md` — costed deferrals only. Near-empty by default; any accepted
  deferral is logged and costed here, never left as a silent TODO.
- ADRs live in `docs/ARCHITECTURE.md` §9 — write one before any hard-to-reverse
  decision (library, schema, threading model, architecture pivot).
- `notes/claude-project-profile.md` — the bootstrap interview record; read once, not
  re-derived.

# Model Policy

Routing lives in `~/.claude/CLAUDE.md` — not restated here. Delegate through the named
global agents; never the built-in `general-purpose` agent, which inherits the
orchestrator's model and bypasses routing. No project agents yet; a Vulkan/MoltenVK RHI
specialist is a candidate later, only if generic agents repeatedly get the RHI wrong.

# Token & Context Rules

- `@`-mention specific files/paths; scope prompts on big repos rather than reading
  broadly.
- `/context` to inspect · `/compact` (focused) after each milestone slice · `/cost`
  before expensive phases (full regression runs, golden-image regeneration).
- Don't paste build/test logs — save to a file and `@`-mention; summarise first, then
  zoom in on the failing part.
- Plan in plan mode, implement in small diffs, compact at each checkpoint.

# Dev & Bug-Fix Discipline

- **Build → test → commit, one change at a time.** One feature or fix per commit; no
  `wip` commits on main. Full loop: read the milestone checklist → plan → implement →
  reviewer mode → `cmake --build` + `ctest` → run the app if the change is visible →
  checkpoint.
- **Bug-fixing:** reproduce first (a failing test or a repro scene); add logging
  *before* reading lots of code. If you can't diagnose it in ~5 minutes, change
  strategy. Fix, verify, then remove the scaffolding logging — no debt left behind.
- **"Completely broken" = assume multiple root causes.** For a sculpt/render bug, audit
  the whole chain (mesh data → topology → brush eval → GPU buffer upload → shader) and
  count expected vs actual at each step before declaring success.
- **Test the user workflow, not just classes.** A smoke test walking the Success Metric
  path matters more than unit coverage %.
- **Refactors leave the tree cleaner**, with the old path deleted in the same change.

# Slash Commands

Global commands that exist and apply here: `/start`, `/end`, `/test`, `/release`. No
project-specific commands are defined.
