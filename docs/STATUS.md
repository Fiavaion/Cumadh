# STATUS.md: Cumadh

Short and current. Updated 2026-12-04 (remesh hand-test fixes: face count, crevice folds, thin-wall bridges; before: remesh rework R1 to R6; UI overhaul S1 to S6; human starters centred on x = 0; Qt's HarfBuzz on Windows).

**2026-12-09, later: the macOS build on a real Mac (branch `macos-build`, not pushed).** First
build and run on a Mac (Apple M5 Pro, macOS 26.6.2, Xcode's AppleClang 21; Homebrew's
`vulkan-loader` and `molten-vk` 1.4.2, `QT_VULKAN_LIB=/opt/homebrew/lib/libvulkan.1.dylib` in
the build tree). Fixed: `0ca222a` the -Wshadow capture (the only compile error); `abde370` the
head-fold test's premise checked on Windows only (macOS QuadriFlow leaves no fold at 19 000; the
zero-fold check still runs); `b497419` **the viewport never drew on macOS** (ADR-036: MoltenVK's
per-present `setNeedsDisplay` took Qt's `QMetalLayer` display lock on the render thread; the
viewport now has its own `CAMetalLayer`); `54f7425` the Material and Lights form labels were
0 px wide under the macOS style; `74084fb` smoke checks ask Qt for the platform's conventions (no
mnemonics, alert titles or full Tab on macOS). Gate: `ctest --preset macos-clang-debug -LE bench`
| `74084fb` | 795 of 797 pass; the two failures are TD-099 (dark-theme ticked check box 2.89:1,
`cumadh_smoke_nav`) and TD-100 (Layers 3 rows at 1366 x 768, `cumadh_smoke_stamps`), both owner
decisions. TD-035 narrowed: the bundle assembles and its smoke passes; the DMG needs the LunarG
SDK's loader (Homebrew's is built for macOS 26). TD-082 and TD-092's timing tests passed on this
Mac in the gate. Still open: the DMG, Developer ID signing and notarisation (owner's Apple
account), Intel, the Linux `renderer.cpp:300` warning, the owner's pen-tablet check.

**2026-12-09: macOS and Linux marked not available (owner decision).** CI on `c88c206`: both
fail to compile, under warnings Clang and GCC treat as errors and MSVC does not
(`src/app/properties_dock.cpp:119` -Wshadow on macOS, `src/render/renderer.cpp:300` -Wextra on
Linux; more are likely behind them). The README, the repo description, the release notes and the
macOS and Linux install pages now say 0.1.0 is Windows only, those two planned. Fixing the builds
is its own phase, not started. Windows CI and clang-format pass.

**2026-12-09: Mudbox removed from public-facing text (owner decision).** README, CONTRIBUTING,
the issue and PR templates, docs/user (the migration page is now `moving-from-another-program.md`,
written for any program), the in-app tutorial, Help menu and tooltip text, and the hotkey page
(no comparison column; `writeHotkeySheet` now refuses to write while a default key differs from
MUDBOX_PARITY §8, so `cumadh_hotkeys_doc_is_current` still guards parity). The release notes and
repo description were edited on GitHub. Code comments, the internal specs and git history keep the
name. The release download is replaced by an MSI built from `5870d33` (still 0.1.0; SHA-256
`F2652A8C...56F01`; `--smoke` and `--smoke-tutorial` pass on an administrative extract). The tag
`v0.1.0` stays on `50bc232`: moving it would need a force-push.

**2026-12-09: 0.1.0 beta released (owner decision).** Version 0.1.0 (`50bc232`); `origin/main`'s
`.gitignore` sweep (`c87c302`) merged, not rebased, so the hashes above stay valid; `main` pushed;
GitHub release `v0.1.0` (a full release, the beta; owner decision) on `50bc232` with `Cumadh-0.1.0-x64.msi` (SHA-256 `2563441E...EFB93`,
built from that tree; six installed-layout smokes pass on an administrative extract). README and
docs/user/install-windows.md point at Releases.

**2026-12-09: unpushed commits re-authored (owner decision).** The 57 commits after `origin/main`
carry the GitHub no-reply address instead of a personal one (dates kept, trees identical); their
hashes changed and are updated in this file and docs/fix-requests.md (the filmed e159151 is now
`2b9a2bf`). The old chain is on the local branch `backup/pre-reauthor-2026-12-09`.

**2026-12-08/09: launch hardening (local, not pushed).** `ab0657b`: no build-machine path in
the binaries (TD-098: the source-tree fallbacks for assets and docs removed, xatlas's assert
without `__FILE__`; the release `cumadh.exe` searched clean), export's Copy textures copies image
files only (new test), FBX import with a ufbx memory limit, images larger than the free memory
refused before allocating (TD-096 in part). Then `.github/workflows/ci.yml` with a read-only token
and the Qt action pinned by commit, and this repo's git email set to the GitHub no-reply address
(owner decisions 2026-12-09). Gate: `ctest --preset windows-msvc-debug` 806 of 806 on `ab0657b`.
Open for after launch: cancel on close for export and subdivision, the viewport after a lost GPU.

**2026-12-08: release gate (`/release`; local, not pushed).** Security, slop, humanize and
production-readiness scans over the change since `origin/main` (pattern searches over the whole
tree), one fresh-context review. Fixed in `555f00b`: the render thread's last-line catch (an
exception from a frame or from start-up stopped the process; now the viewport stops with a
message), dead accessors, one paint `lerp`, autosave and alpha logging, the work desktop's host
name. Deferred: TD-095 to TD-098. The guides goldens were rebuilt from the 2026-12-04 remesh
rework with the owner's sign-off. Gate: `ctest --preset windows-msvc-debug` 804 of 805 on
`0ab6773` plus the fixes (the one failure the stale guides golden), GPU label 35 of 36 after the
last render-thread edit, then `cumadh_smoke_guides` 1 of 1 on the new goldens. Owner decisions
open: git author email, crafted-file limits (image, FBX, manifest JSON, export texture copy),
cancel and close behaviour, `.github` permissions.

**2026-12-04, later: the ear lobe (local, not pushed).** The Head's lobe came out blocky: on a
wall thinner than a quad QuadriFlow's integer solve made quads 1.6 to 2.7 times the side its scale
field asked (the scale field followed the density), each spanning both sides of the lobe. Such a
quad is a **bridge** (`remesh/bridges.h`: corners' nearest points facing more than 120 degrees
apart, each behind the other's surface; not two walls facing across a gap). A piece left with
bridges is solved again with the same seed and twice the density around them while that cuts them
to 3/4 or fewer, else with the next seed from the density first asked for. Seeds put the bad spots
in different places (on the Head seed 0 had clean ears and 36 eyelid bridges, seed 1 bad lobes),
which is why the same seed matters. Committed → now (largest distance both ways, % of the
diagonal; folded edges; flipped faces): Head without levels (the default) 1.34 → 0.87, 28 → 44,
6 → 9; Skull without levels 3.26 → 2.77, 377 → 355, 102 → 96; Head with levels 1.37 → 0.94,
152 → 126, 53 → 89; Head (Stylised) 1.23 → 1.27, 393 → 366, 397 → 70 (crease spikes 66 → 14);
Skull 2.79 → 3.41, 1 189 → 1 004, 1 208 → 878 (its nasal rim now spiky at the top level, shredded
inside before); the other six unchanged (Female Body kept its first attempt, five had no
bridges). The lobe comes out in quads of the size asked; the mouth's corners are as before.
- **Gate records** (uncommitted: `src/remesh/bridges.h`, `bridges.cpp`, `CMakeLists.txt`,
  `remesh_piece.cpp`, `tests/remesh/remesh_pieces_test.cpp`, this file):
  `cumadh_headless "[remesh]~[.]"` (release) |
  53 test cases, 16 210 assertions, all pass (133 s); `ctest -R "remesh|smoke_guides"` | 5 of 6,
  `cumadh_smoke_guides` fails as above (mean 7.589, the same candidates); `cumadh_remesh_bench` 2 M |
  26.4 s (quad remesh 23.8 s), 20 222 faces, all four passes; `cumadh_remesh_quality` the nine
  starters, `head-base`, `skull-base` (release) | numbers above. Full suite not run.

**2026-12-04: owner hand test of the remesh, "still needs improvement - eye socket and ear", "the
mesh should have the poly count I set" (local, not pushed).** Owner's decisions: the count is the
target (no levels by default, within about 3 %; Automatic stays); shards fixed locally first.
- **Levels**: None (the default), Automatic or 1 to 6 in the dialog (`RemeshOptions::levels`
  optional); with none the cage fit fits the polygons themselves (`CageFitOptions::polygonal`).
- **Face count**: QuadriFlow's integer solve pairs up the position field's singularities (about
  760 on the Hand at 20 k) and each pairing adds or takes away a strip: it made 78 to 98 % of the
  ask between asks a few hundred quads apart (not the scale field, which asks for the target
  within 0.4 %; not the routing: min-cost flow and other region radii gave the same). The count
  the solve's lattice covers predicts the extracted mesh within 0.5 %, so each run tries up to 6
  asks (`QuadRemeshInput::countDraws`, QuadriFlow's `ComputeIndexMap` split in two,
  `third_party/quadriflow/README.cumadh.md`) and extracts the nearest. Starters at 20 k: Head
  19 550, Head (Stylised) 20 272, Skull 20 119, Planar Head 20 121, Hand 20 378, Foot 19 729,
  Female Body 20 052, Rabbit 20 114, Bear 20 492 (all within 3 %; before: Hand 16 455, Head 18 771,
  Planar Head 21 654). A try costs about 6 s on the Hand, 2 s on the 2 M bench.
- **Shards**: crease steering of the field (`steerAlongCreases`); the untangling's knots in ring
  steps 2, 3, 5, kept only if no rougher (`kUntangleRoughness`); in reprojection a **fold
  repair** (`reproject.h`): a level face turned against the source where its corners landed has
  its corners relaxed, at most 8 rounds. Folded edges over all levels, without → with the repair:
  Head 348 → 152, Head (Stylised) 1 154 → 393, Skull 3 362 → 1 189, Female Body 797 → 252,
  Hand 28 → 8, Rabbit 6 → 2; crease spikes down 88 to 97 %; largest distances up on some (Female
  Body source → new 0.226 → 0.514 % of the diagonal, Head new → source 0.365 → 0.546): the relaxed
  vertices bridge the crevice instead of pleating on its walls. Still open: the Head's ear lobe
  (the base folds there, the levels follow it blockily) and the Skull's nasal cavity.
- `tests/golden/guides_off.png` and `guides_on.png` no longer match: candidates (unguided 22.07
  degrees, guided 11.05, 9 784 and 10 015 quads) wait for the owner's sign-off.
- **Gate records** (uncommitted, the files of this entry's commit): `cumadh_headless
  "[remesh]~[.]"` (release) | 51 test cases, 15 811 assertions, all pass (113 s; was about 11 min);
  `ctest -R` remesh degenerate input, bench small, quality small, `cumadh_smoke_remesh` | 4 of 4;
  `cumadh_smoke_guides` | fails on `guides_off.png` (mean 7.59, limit 2), the goldens above;
  `cumadh_remesh_bench` 2 M | 23.3 s in all (quad remesh 21.0 s), 20 222 faces, all four passes;
  `cumadh_remesh_quality` nine starters (release) | all within 3 % of the count. Full suite not run.

**2026-12-03: remesh rework R1 to R6 (docs/design/remesh-rework.md; local, not pushed).** Owner's
hand test: "remesh is all over the place", "maintain volume and shape". R1 quality tool
(`cumadh_remesh_quality`), R2 fold-safe reprojection and per-piece remesh, R3 cage fit, R4
adaptive density (curvature and thinness) on by default, R5 guide curves that steer, R6: seed
retries dropped and then restored (owner's decision: shape first), now kept by the fitted base's
folds and limit-surface distance (ADR-024 R4 amendment), the short-piece retry bounded (QuadriFlow's slope walk could run out of memory
on the guided Skull, 202 s; now 16 s), the TD-021 estimate refitted, Head and Skull close-ups in
`--smoke-remesh --smoke-output`, user guide. Top level at the defaults, % of the diagonal
(`cumadh_remesh_quality --all`, release; before = before the rework):

| Case | out max | back max | volume % | cage max | folded edges |
|---|---|---|---|---|---|
| Head | 0.746 → 0.295 | 2.497 → 0.441 | -0.113 → -0.003 | 3.017 → 0.755 | 1 256 → 382 |
| Skull | 2.219 → 1.401 | 5.348 → 1.895 | -2.876 → -0.072 | 5.936 → 3.390 | 12 949 → 2 355 |
| Rabbit | 0.135 → 0.044 | 0.121 → 0.033 | -0.007 → -0.005 | 1.332 → 0.411 | 34 → 1 |
| Foot | 0.132 → 0.026 | 0.052 → 0.029 | -0.007 → -0.005 | 0.631 → 0.240 | 60 → 5 |
| Female Body | 1.069 → 0.446 | 5.830 → 0.354 | -0.752 → -0.025 | 6.918 → 0.618 | 3 646 → 2 104 |
| Head, guides | 0.814 → 0.147 | 2.113 → 0.367 | -0.099 → -0.004 | 3.076 → 0.765 | 1 484 → 691 |

Targets: distance < 0.2 both ways, volume < 0.5 %, cage < 1 %, no folds. **Met in full only by
Planar Head and Hand** (Rabbit 1 folded edge, Foot 5). Misses: the Head's distance and folds (ear,
eye corners, mouth corners; without the seed retries it was 0.337 / 0.936 and 720 folds, at a
third of the time: 19 s against about 60); the Skull's nasal cavity and thin walls still fold; Female Body folds; volume
is within target everywhere. Guide row (10 degrees, 1.10 times the singularities): Head 10.56,
1.00 (angle just missed; 8.87 without the seed retries); Skull 11.21, 1.03 (angle missed; R5's
9.53 came from a cranium at 1.8 times its share). 2 M bench (no seed retry on it), idle, release:
at `f728564` 30.0 s quad remesh (of which the cage fit 5.2 s), 3.35 s reprojection, 33.3 s in all;
with the region search walked nearest first (same results, `cage_fit_s` now in the bench's JSON)
26.5 s quad remesh (cage fit 0.62 s), 2.6 s reprojection, **29.1 s** in all, so §2's 3 s for
reprojection and cage fit together is 3.2 s, within the 10 % tolerance; peak 1 310 MiB, estimate
1 670 (28 % above). `tests/golden/guides_on.png` no longer matches (R5): a candidate waits for the owner's
sign-off. The fresh-context review of R2 and R3 ran; its fixes are `e7d2032`, `40070d8`,
`f780cf8`. Open: the owner's look at the pictures and hand test (MSI built at `f728564`), the new
golden. **Gate records** (region search nearest first): `cumadh_headless "[remesh]~[.]"`
(release) | `0da23e4` | 50 test cases, 15 601 assertions, all pass; `ctest -R
"cumadh_remesh_quality_small|^cumadh_smoke_remesh$"` (release) | `0da23e4` | 2 of 2;
`cumadh_remesh_bench` 2 M | `0da23e4` | 29.1 s, all four passes. (Seed retries restored):
`cumadh_headless "[remesh]~[.]"` (Debug) | `546e3ea` | 49 test cases, 13 818 assertions, all
pass; `ctest -R "cumadh_remesh_quality_small|^cumadh_smoke_remesh$"` | `546e3ea` | 2 of 2;
`cumadh_remesh_quality --all` (release) | `5fc33d8` (`546e3ea` changes only when the BVH is built)
| 18 cases run. (R6): `cumadh_headless "[remesh]~[.]"` (Debug)
| `d7da1d3` | 46 test cases, 13 756 assertions, all pass; `ctest -R` remesh degenerate input,
bench small, quality small, `cumadh_smoke_remesh` | `d7da1d3` | 4 of 4; `cumadh_smoke_guides` |
`d7da1d3` | fails on `guides_on.png` only (mean 8.19, limit 2), as since R5. Full suite not run.

**2026-12-03: UI overhaul, option A (docs/design/ui-overhaul.md; local, not pushed).** Owner's hand-test request: tools, stamps, stencils and presets hard to find. Six slices: S1 shell (tabs on top, bottom tool tray, Properties top right, Layers and Objects bottom right, Windows menu, layouts Sculpting / Painting / Custom saved and restored), S2 one Properties panel in collapsible sections (the Falloff dock gone), S3 library grids with search, Favourites (Ctrl+D) and Recent, S4 brush tiles with rendered thumbnails (`tools/brush_thumbnails`, `--check` ctest) and calmer selection colours, S5 quick brush popup (Shift+Space) and Find Command (F3), S6 tool status line, tutorial, guide and translations. A LibraryView crash while a popup was destroyed with focus in its grid is fixed (`fd9cd3e`, regression step in the stamps smoke). Open: the Painting layout fix, one fresh-context review, the MSI for the owner's hand test.

**2026-12-03: owner hand test, "mirroring and its shortcut doesn't work".** Cause: the 13 human
starters (C-003 part 2) kept Blender Studio's side-by-side layout (the Head at x = 1.65 to 1.92),
so World X symmetry mirrored strokes into empty space; X itself toggles (`cumadh_smoke`, the
tutorial smoke). Fix: `tools/export_blender_starters.py` centres each export on x = 0 and the
committed OBJs were moved the same way (vertex lines only); new test "Every starter is centred
on x = 0". `cumadh_headless "[starters],[fewseams]"` | uncommitted (assets/starters, tool,
test, assets/README.md) | 15 test cases, 863 assertions, all pass. MSI rebuilt for the hand test.

**2026-12-03: owner hand test, "no way to see if there is a submenu".** Cause: vcpkg's qtbase
was built without HarfBuzz (`default-features: false`), and then Qt drops private-use
characters, so every Windows 11 style icon (Segoe Fluent Icons glyphs) was blank: submenu,
combo and spin arrows, menu ticks, tree expanders, dock buttons. CI's prebuilt Qt has it.
Owner approved (vcpkg.json): qtbase `harfbuzz` on Windows, which brings FreeType (and brotli,
bzip2) there too; RESEARCH licence rows; their licence texts in the installer. New check in
the keyboard-UI smokes: a checked submenu item draws its tick and arrow (17 and 14 px).
LESSON-BUILD-038. `ctest -R` hotkeys doc, smoke, smoke_nav, smoke_tutorial | uncommitted
(vcpkg.json, cmake/CumadhInstall.cmake, src/app/smoke_ui_checks.cpp, docs) | 4 of 4 pass;
format clean.

**2026-12-02, late: C-004, few-seams Auto UV (ADR-034; local, not pushed).** Owner decisions
the same day: limbed meshes fall back to xatlas's charts (TD-093), the PRD M5 must keeps
testing the Charts method, "Keep seams off the front" on by default, density painted only.
- **Few seams is the default Auto UV method:** one chart per piece, cut along cheap seams
  (protect, attract and the front rule set the cost), flattened by LSCM then ARAP
  (`src/uv/few_seams.h`, `src/uv/flatten.h`, Eigen SparseLU in `cumadh_uv_solver`). The
  tutorial head: 1 chart, seam 3.94 (0.36 on the front) against 8 charts and 23.9; L2 stretch
  1.094, 0 overlaps. Head, Dog, Male Body, Hand and Torus fall back whole to Charts (TD-093).
- **Painted Density** (Mesh > UV > Density; `.cumadh` v2 optional key `density`, no version
  bump); dialog: Method, Keep seams off the front, Density strength (1-4, default 2).
- **Packer fix:** a packing in which xatlas silently shrank a chart larger than the tile no
  longer counts as a fit (changes large charts' layout; the reported density is now true).
- **Formatting:** `d373db0` (remesh) was not clang-formatted, so CI would fail again; fixed in
  its own commit.
- **Review:** one fresh-context pass; its two bugs (few seams could not be cancelled until it
  finished, Male Body 11 s in debug; a one-edge painted seam made a closed piece fall back)
  are fixed in `13b4d9f` with regression tests.
- **Gate record:** `cumadh_headless "[uv],[io],[remesh]"` | `13b4d9f` | 161 test cases, 493 391
  assertions, all pass; `ctest -R` hotkeys doc, tutorial, uv and remesh smokes | `13b4d9f` | 4
  of 4. Format check clean. Full suite not run (user rule).
- **Commits:** `845ad43` (remesh formatting), `13b4d9f` (C-004). Local `main` is now seven
  commits ahead of `origin/main`.

**2026-12-02, night: animal starters, more human starters, CI repair (local, not pushed).**
`origin/main` is `71ae998` (pushed on the user's word that afternoon). Local `main` adds four
commits. **Their push was refused by this session's permission check: the user pushes them.**

- **CI on `71ae998` (run 46930539516) is red:** clang-format (the C-003 files were not
  formatted; fixed in `42148d4`) and two macOS tests. `The tutorial head's eye sockets remesh
  alike and without a crease` left 12 folded edges on macOS: on Windows, targets 19 000 and
  30 000 left 20 and 4 the same way. `d373db0`: without preserveSharpEdges a fold is any edge
  past 90 degrees (150 with it), relaxed 32 passes a round for up to 20 rounds; new regression
  test for both targets. The other macOS failure is a stroke-timing test 0.06 ms over
  (TD-092, not touched by that push). Linux and Windows passed.
- **C-003, part 3, `36a3959`:** File > New From Starter has submenus Primitives, Humans,
  Animals (index kinds `primitive`, `human`, `animal`; `model` is gone). **Animals** (Dog, Cat,
  Horse, Cow, Pig, Bear, Rabbit, Bird, Fish) are Cumadh's own, from skeletons in
  `tools/build_animal_starters.py`: one closed, all-quad, mirrored piece each, 2 958 to 7 867
  quads, UVs; the script rebuilds the committed files byte for byte. **Humans** gain nine CC0
  meshes from the same Blender bundle (stylised head, bodies, hand and foot; realistic foot and
  skull; planar head and skull). 27 starters, about 13 MB of OBJ in `assets/starters`.
- **Not started:** C-004 (density-aware Auto UV): it needs an ADR and the user's review first.
- **Gate record:** `cumadh_headless "[io],[remesh]"` | `36a3959` | 136 test cases, 408 618
  assertions, all pass; `ctest -R` hotkeys doc, tutorial, remesh and guides smokes | `36a3959` |
  4 of 4. Format check clean. Full suite not run (user rule: only when asked).

**2026-12-02: work desktop, fix requests from FiavaionTuts (`docs/fix-requests.md`).** The user
made this PC the development PC (memory `cumadh-project-setup`). This work was pushed that
afternoon (`df13127..71ae998`).

- **Fresh-image smoke (TD-023, partly):** PASS on this PC with the kit's MSI after
  `755c66e` (msi_smoke.ps1 still looked for the product as "Cré"). This PC has developer tools,
  so it is not a clean image; Windows Sandbox did not start (memory pressure from the user's VMs).
- **C-002, `95399d8`:** Remesh smooths a level coarser than the target by Catmull-Clark steps first
  and untangles QuadriFlow's folded knots. Tutorial head, defaults: sockets' largest fold 27.6 /
  25.0 degrees before, 9.3 / 9.9 after; no folded edge. Target quads default unchanged (20 000).
- **C-003, `3bd8747`, `bbc95ae`:** File > New From Starter (assets/starters, io/starter_library.h):
  five generated quad primitives (tools/gen_primitives.py) and four CC0 human base meshes from
  Blender Studio (Head, Male Body, Female Body, Hand; tools/export_blender_starters.py). Each
  replaces the scene (TD-090: Mudbox's Create adds to it). No sculpt-grade CC0 quadruped was
  found, so the user chose new animal base meshes of Cumadh's own (done that night, above).
- **C-004 (Auto UV), widened by the user:** results like a dedicated auto-UV tool: painted attract,
  protect and **density**; on a head no seams on the face, a denser face, seams and less density at
  the back. Not started: it needs an ADR (seam placement for few charts, a parameterisation that
  honours density) before code.
- **Gate record:** `ctest --preset windows-msvc-debug -j 4` | `bbc95ae` plus TECHNICAL_DEBT.md |
  755 of 757: `cumadh_hotkeys_doc_is_current` (the page then regenerated, `6399c6c`, passes) and
  TD-091 (a recovery test that fails on this PC only).

**2026-11-27 and 28: merged and public.** `main` is `df13127`; it is the only branch, here and
on the remote.

- **PR #6** (final regression pass and the 10 % timing tolerance, `b749155`): merged without
  CI on the user's word, because Actions refused every job on the private repository for
  billing. **The repository was made public on 2026-11-27**, which makes standard runners
  free; the run on `main` then passed on all four jobs (run 46138507173), the first macOS and
  Linux build of that work.
- **PR #7** (`907c330`): README rewritten for outside readers, `CONTRIBUTING.md`,
  `SECURITY.md`; `000_start.md` untracked and ignored (a per-machine note).
  **PR #8** (`df13127`): issue forms and a pull request template under `.github/` (user
  approval 2026-11-28). Both merged on green CI.
- **Secrets:** gitleaks over all 447 commits found none. The user's personal email address
  is the author and committer address of every commit, and is in the old `000_start.md` in
  history. History was not rewritten.
- **GitHub settings:** description and topics, secret scanning with push protection, private
  vulnerability reporting, Dependabot alerts, delete-branch-on-merge.
- **Branches:** every merged remote and local branch deleted. `m5-stale-2026-11-25` was
  force-deleted (tip `622f12b`) after its ten commits without a same-titled commit on `main`
  were compared with `main`: the work is there, some of it in a later form.
- **Gate record:** no local gate was run for these documentation changes. CI on PR #8,
  `38b41a2`: clang-format, linux-gcc-debug, macos-clang-debug, windows-msvc-debug all pass.
  The last local full suite is the one below (`28fd0bd`, 750 of 751).

**2026-11-26, night: final regression pass, on `final-regression` off `main` (local, not
pushed; eleven commits).** `main` is `03c52c7` (PR #5 merged; its CI run and the run on `main`
are green on all four jobs).

- **Debt closed** (TECHNICAL_DEBT.md, Resolved): TD-022 (the remesh must as a release-only
  ctest entry), TD-031 and TD-045 (crash files for abort, invalid parameters, pure calls and
  worker-thread stack overflows), TD-046 (an orphaned autosave goes to one session at a time),
  TD-057 (a notice when an older-format project is opened), TD-080 (timer tests run alone),
  TD-083 (topological symmetry carried a saturated Smooth 91 % too far across a soft freeze
  edge), M4 review F3 (a renderer restart in the middle of a paint stroke, now a smoke step).
  **Narrowed:** TD-059, TD-060, TD-084. **New:** TD-086 (performance musts not confirmed
  tonight), TD-087 (Foamy, Knife and Fill under TD-083's rule), TD-088 (`cumadh_smoke_nav`
  flaky once), TD-089 (a test gap the mutation sample found).
- **Review:** one fresh-context read of the diff: no blockers; its three fixes are in
  (`28fd0bd`).
- **Gate record:** `ctest --preset windows-msvc-debug` | `28fd0bd` | **750 passed, 1 failed of
  751** (2765 s). The failure is `cumadh_smoke_nav` 'keyboard-ui', which passed 2 of 2 alone
  afterwards (TD-088). Format check clean. POSIX crash handling was compiled and run alone in a
  `gcc:13` container (`-Werror` clean; access, abort and worker overflow each leave a report);
  the rest of the diff has not been built off Windows: CI will be its first macOS and Linux build.
- **Benchmarks (release, RTX 3080 Laptop): not a valid run.** The laptop was loaded by other
  work (73 GB committed on 32 GB, CPU 30-70 %). Viewport: 207 fps at 20 M triangles (must 30,
  pass). Stroke latency p95 55-95 ms (must 16), 8 k paint p95 50-222 ms (must 32), layer toggle
  p95 150-225 ms (must 100), remesh 30.5 s (must 30). October's `m6` build, built and run in
  the same minutes, measured the same, so nothing has regressed; the musts rest on the
  October figures until re-measured on a quiet machine (TD-086, 15 minutes).
- **2026-11-27: 10 % tolerance on timing targets (user decision).** PRD §5 says so and the
  stroke, paint, layer, render and remesh benchmarks apply it and report `tolerancePercent`.
  Re-measured in the evening on the same laptop, still loaded (about 7 GB of 32 free): 8 k paint
  p95 24.5 and 26.1 ms (limit 35.2, pass), layer toggle p95 75 ms (limit 110, pass), remesh
  26.8 s (limit 33, pass). **Stroke latency still fails:** p95 28-32 ms against 17.6 (p50
  16-17 ms); it is the one must TD-086 still waits on a quiet machine for.
- **Mutation sample:** 16 deliberate bugs in headless code (undo, multires, sculpt, paint,
  bake, project I/O, remesh, UV, recovery), each built and run against its module's tests: 13
  caught, 3 not. Two of the three now have a test (the write filter around a frozen vertex; a
  project camera whose far plane is not beyond its near plane); the third is TD-089 (a painted
  seam of one edge). The two new tests were added after the gate run above and pass.
- **Not done in this pass:** the real-app and accessibility hands-on checks (no UI was changed tonight); anything needing a Mac, a fresh Windows image
  or a new dependency (TD-023, TD-030, TD-035, TD-036 and the items that wait on them).

**2026-11-26: renamed from Cré to Cumadh (ADR-033, user decision: full rename), on branch
`cumadh-rename` off `main` (local, not pushed).** Namespace `cumadh::`, targets `cumadh_*`,
executable `cumadh`, `.cumadh` projects, `cumadh-*` format names, installers' names. `.cre`
projects and `cre-*` files still open; preferences and autosaves under the old name are not
migrated; the installers register `.cumadh` only. The text below this note predates the
rename but has had the name replaced by the script.

**Audit of 2026-11-25** (`docs/AUDIT-2026-11-25.md`): made on a stale local `m5`
(157 commits behind `main`; read the report's first section). Ported to this branch: preset
loss on a failed save, non-finite offsets, a stroke stuck after a lost pen release, atomic
material and light saves, the UV layout's tile grid, preferences write failures, export
overwrite and map base names, an empty bake reported as success, Merge Down onto a locked
layer, two fence failure paths in the GPU paint engine. The report's open items were not
re-checked against `main`. The stale branch `m5-stale-2026-11-25` was deleted on 2026-11-28 (above).

**Gate record:** `ctest --preset windows-msvc-debug` | `bc65486` + refreshed translations |
**734 passed, 11 failed of 745** (1747 s). All 11 then fixed and re-run (18 recovery, autosave
and hotkeys-doc tests pass; the full suite was not run again): nine were the rename's (the
test scripts' `-DCRE=` argument, which the script's rule missed, and a test that expected the
three bytes of "cre"); two were date bombs in `tests/app/recovery_folders_test.cpp`, whose fixed
date of 2026-10-09 passed the recovery code's one-month rule on 2026-11-09 and fails on `main`
too. `cumadh_smoke_freeze_scale2` passes here (it failed on the stale branch, TD-017).
**Final gate:** `ctest --preset windows-msvc-debug` | `40cdd6c` | **745 passed, 0 failed of 745**
(1779 s).

**2026-11-26, later: first CI run and the audit's open items.** No CI job had started since M0
(the account's billing stopped them), so PR #5's run was the first of the M1-M6 tests on the
runners: 9 failures (6 macOS, 2 Linux, 1 Windows), none from the rename. Fixed: an empty accessible name on macOS, the paint smoke not waiting for the environment
(unverified: no lavapipe here), the crash-recovery tests' Qt platform on macOS (unverified: no
Mac), a seed-dependent undo test, two limits narrowed to Windows / Windows 11 (TD-081, TD-082).
`Guide curves pull the edges ...` failed on macOS (18.7 against 21.9
degrees, 14.4 % better where the test asked for 15 %): the margin is now 10 % (user decision
2026-11-26; the share within 15 degrees is unchanged as the second check). The audit's open items were
re-checked against `main` (the report's first table): bookmarks leaking between projects,
Delete Highest Level, the map folder, copied textures with one name and paint buffers freed in
use are fixed; TD-083 and TD-084 are new. **Gate:** targeted tests only for these commits
(user decision 2026-11-26: no full suite unless asked); the last full run is `40cdd6c` below.

**2026-11-26, evening: CI is green for the first time since M0.** Run 45859193401 on
`1707ce4` (PR #5): clang-format, Windows, macOS and Linux all pass, so the macOS and Linux
fixes above are confirmed and "macOS CI green" is met for M1-M6 for the first time. The
Blender checks, which CI cannot run, pass on this PC (Blender 5.1.2, Arnold for Maya 2026,
debug build of `573f363`): `cumadh_fbx_export_imports_in_blender`; `tools/vdm_validate.py`:
VDM in Cycles max 0.0159 % of the diagonal, in Arnold 0.0306 % (must: 0.5 %); normal map
against Blender's bake 99.983 % of interior texels within 1 LSB, max 4. The audit's last open
rows are closed (map-folder refusal checked in `cumadh_smoke_project`; PRD musts re-checked).
The next run (on `d078e08`) failed on Linux only, in `cumadh_smoke_uv`, a frame-comparison
race on lavapipe: the smokes now wait for the environment (`9bcf712`), and it is a known
Linux issue, not a merge blocker (TD-085, user decision 2026-11-26).

## Now

**M0-M6 and the final regression pass are on `main`**; CI green on Windows, macOS and Linux at
`df13127`; `origin/main` is `71ae998` (red: see 2026-12-02, night). Local `main` is seven
commits ahead, with the CI repair and C-004: **the user pushes it.** Open code work: none requested; next
Auto UV work is TD-093 and TD-094.

**Next, in order (all need the user or hardware):**

1. Stroke latency on a quiet machine (TD-086, 15 minutes): the one performance must still
   failing, p95 28-32 ms against 17.6 on a loaded laptop. Quit Docker Desktop, `wsl
   --shutdown`, on mains, then `cumadh --bench-stroke 5000000` (release).
2. The MSI on a fresh Windows 11 image (TD-023; this laptop is Windows Home, so no Windows
   Sandbox), then the Mac DMG build, notarisation and launch (TD-035).
3. The usability test (n >= 3).

**Also the user's:** the normal-map threshold in `tools/vdm_validate.py` (backlog F7); the
code-signing certificate (TD-024); turning on GitHub's "Keep my email addresses private", after
which the repository's git identity moves to the noreply address; a contact address for a code
of conduct (the one item GitHub's community checklist still lacks).

**Blockers:** none for code. A release is blocked on items 1 to 3.

**Unseen:** the issue forms have not been looked at rendered
(github.com/Fiavaion/Cumadh/issues/new/choose).

The sections below are the record of earlier sessions, newest first.

### Polish pass (2026-10-10, after the final QA re-check)

The re-check said "ready"; its small items are fixed, one commit each, so the manual pass finds
new things. Page Up/Down step the level from any focused control (sliders keep their arrows);
quoted "Copy as path" paths work in every typed path field; Enter in the displacement map field
takes the path, not Import; a missing file says "Cumadh cannot find the file" (Open Recent offers
Remove from List); no-UVs paint refusal names Auto UV; the Material panel says when paint
covers a channel's texture; status messages reach screen readers whole; first autosave folder
unnumbered; spin boxes drop their selection on focus loss; a diagonal dolly drag moves (and
counts in tutorial step 1). **Seam hairline** (item 5): the cause was mips, not missing
dilation: the 2-texel padding halves per mip level and a 4 k texture is viewed at mip 1-3, so
the transparent gutter bled into chart edges; padding is now side / 256 (16 at 4 k; ADR-019
seam note amended; TD-078 for coverage-aware mips). **Half-screen windows** (item 8): the side
columns give way (viewport 320 px or 45 %, floor 240), dock tab bars scroll, Camera and Brush
Presets scroll sideways, the Sculpt Tools tray reflows 5 -> 3 columns; installed app at half of
1920 x 1080: 100 % viewport 424 px, 150 % 277 px with every brush in view (TD-079: 320 not
reachable at 150 %). TD-070/TD-071 unchanged. Logged TD-078..TD-080.

Verified: Windows MSVC debug non-GPU **704/704** (rerun on the final tree 703/704: TD-080's
timer test under load, 3/3 alone), GPU **36/36** twice; clang-format clean; clang mac-flags
check 325 files, 0 diagnostics; Linux container debug **732/732** on the final tree (2 skipped:
Blender, a locale test); MSI 15.4 MiB, SHA-256 CDBE0627...395E472, `msi_smoke.ps1` PASS;
release latency: stroke p95 7.1 ms (budget 16), 8 k paint p95 5.0 ms (budget 32). Installed MSI,
unelevated: every item checked, tutorial steps 1-4, import -> Shift+D -> sculpt -> Auto UV ->
paint -> save -> reopen intact; uninstall clean.

### Last fix pass (2026-10-10, after the release-MSI QA pass)

**B1 fixed** (the first single-letter hotkey after a panel click was swallowed): panel controls
kept every key without Ctrl/Alt/Meta; now each kind keeps only what it uses (text and spin
boxes what they type; buttons Space/Enter/arrows; lists and sliders their navigation keys; Tab
everywhere; `widget_keys.h`, the Layers list too). Tests: `widget_keys_test.cpp`, a UI check
that clicks the Sculpt tray button through Qt's platform input and sends B, W, X and digits
(`hotkey_focus_checks.h`; fails with the old rule), and `cumadh_smoke_tutorial` step 2 now clicks
Sculpt, presses B and drags. Release app by SendInput, fresh profile: size 15 -> 175, no
stroke, title unmarked. Small items: typed or pasted displacement-map paths detect the type
(Enter, leaving the field, Import); the guide's front page names itself once; Hotkeys > Export
confirms with the file; "Randomise" (and a British-spelling test over every tr() string and
guide page); long status messages elided before the level indicator with the whole text as
tooltip (`app/status_bar.h`). **S6** (groove along the mirror under a large brush): overlapping
mirror copies now share the dab, each 1 / (1 + overlap), summed where both reach, capped at one
dab; overlap from the brush's stroke cross-section (ADR-012 amended). The ridge's top is on the
plane, 0.98-1.05 x the stroke alone (was 3/7/16 % dip); no golden changed. **S7**: not
reproduced idle (QA's sphere at level 3, same curves, 20 k quads: 7.1 s guided, 6.8 s not, in
the release app); contention makes QuadriFlow 2-6 x slower (TD-075); Cancel acts between its
phases only (TD-076). **S8**: QA's mesh is not zero-area (one real triangle; level-4 area 0.10
x diagonal^2), its remesh is valid (24 976 quads, 10.9 s); needles wait 6.5 s for QuadriFlow's
refusal (TD-077). `cumadh_smoke_stamps`' box check allowed the exact half-step rounding.
LESSON-UI-018, LESSON-ARCH-014, LESSON-BUILD-032, LESSON-PERF-022.

Verified: Windows MSVC debug non-GPU **696/696**, GPU **36/36** serially (stamps after its
fix); clang-format clean; clang mac-flags check 322 files, 0 diagnostics; Linux container
(Ubuntu 24.04, GCC 13) debug **724/724** under xvfb (2 skipped: Blender, a locale test); MSI
15.4 MiB, SHA-256 31F9A5CE...C5881F, `msi_smoke.ps1` PASS; release latency once: `--bench-stroke
5000000` p95 7.1 ms (budget 16), `--bench-paint 1000000` spacing 0.1 p95 4.8 ms (budget 32).

### Final integration (2026-10-10)

Closed: **TD-072** (windows kept on a screen: `app/window_placement.h`; scripted runs placed on
the primary, the app moved back when off every screen or after a monitor goes; the scale-2
freeze smoke passes again); **TD-063's dialog part** (Remesh shows the estimated memory live and
caps the target at what the budget holds; Linux/macOS fit still unmeasured); Hotkeys > Import
says how many shortcuts changed; an image already on the stamp/stencil shelf is not added
twice (content hash); the not-mirrored stroke message names Tangent or Topological. Pacing
amended (ADR-032): three frame starts per refresh while stroking, so at a real 60 Hz stroke
p95 is 9.8-10.0 ms (was 12.6-12.7), paint 7.1-7.3 ms; 120 Hz 7.1 / 4.9 ms; idle CPU 0.
Lessons renumbered at the merge: qafix's LESSON-BUILD-031, LESSON-TEST-044.

Verified (one pass after everything): Windows MSVC debug non-GPU **689/689**, GPU **36/36**
serially (`cumadh_smoke_freeze_scale2` included); clang-format clean; clang mac-flags check 320
files, 0 diagnostics; Linux container (Ubuntu 24.04, GCC 13): debug **717/717** under xvfb (2 skipped: Blender, a locale test), debug and release builds 0 errors; MSI 15.4 MiB, FileVersion 0.0.1.0,
`msi_smoke.ps1` PASS (install, seven installed smokes, uninstall).
### Final regression pass: cross-platform fixes (2026-10-10)

Audits found Linux (GCC 13) and Apple clang `-Werror` breaks and platform-fragile tests; CI is
down, so a Linux container and a clang syntax pass stood in. Fixed: four GCC errors and six
clang diagnostics; a POSIX file-time test bug; Auto UV stretch judged by L2 and a P99 (ADR-025
amendment); QuadriFlow's per-library `std::shuffle` (kept, user decision) handled by remesh bars
re-derived for MSVC and libstdc++ and the guide goldens compared on MSVC only (ADR-026
amendment, TD-061); the Blender FBX check finds any version (5.2 runs); three smokes now fail on
validation errors; `package_linux.sh` names each plugin folder and takes `CUMADH_QT_PREFIX`;
**TD-021 closed**: remeshes whose QuadriFlow estimate (44 kB a quad + 0.8 kB a solved
triangle) exceeds the memory budget are refused up front. LESSON-BUILD-028/029, LESSON-TEST-043.

Verified: Windows MSVC debug non-GPU **672/672** (Blender check runs), GPU **36/36** serially; clang mac-flags pass 312
files, 0 diagnostics; clang-format clean; Linux container (Ubuntu 24.04, GCC 13, Qt 6.11.2):
debug **700/700**, release **700/700** (2 skipped: Blender, a locale test), 0 compile errors;
`cumadh_smoke_dirty_upload` flakes on lavapipe release (TD-062); AppImage built, AppDir `ldd` check
clean, `--smoke` and `--smoke-render` pass under xvfb (TD-036 narrowed). Logged TD-061..TD-063.

### QA fix pass (2026-10-10, branch `m6-qafix` from `a4f5aab`)

The real-app QA pass (installed MSI, ~15 sessions) found no crash or data loss; its 19 items
are fixed, each with a test or smoke check: grid drawn behind the meshes (no fogged lower
half); every dialog fits 1280x720 logical (`dialog_fit_checks.h` in `--smoke-nav`); control
characters fixed and refused by `check_format.py`; Tutorial panel kept in front in paint
mode; painted projects open in lit shading; damaged projects get a "Could not open project"
box; imports without polygons refused; displacement map type picked from the file's channels,
a failed import keeps its dialog; Layers list always in view; unchecked boxes and the falloff
preview right after a theme switch; English plurals (`%n`, cumadh_en.ts); guide window titled by
page; Tangent mirror status; autosave folders named after the scene; no tutorial over the
recovery prompt; remesh refuses under 12 triangles; Extract explains missing UVs. Qt's
colour dialog spelling deferred (TD-070); very short Layers panels (TD-071).
Verified (Windows MSVC debug): non-GPU 673/673; GPU 35/36, the one failure
`cumadh_smoke_freeze_scale2` from this machine's new monitor layout (window off screen, the
m6 build too; TD-072); clang-format clean; second real-app pass in the fix report.
### M6 latency fix: viewport pacing (ADR-032; `m6-latency` from `m6` a4f5aab, 2026-10-10)

The final regression audit found PRD M2 "brush latency <= 16 ms at 5 M" and M4 "8 k paint stroke
latency <= 32 ms" failing end to end at 120 Hz (FIFO present queue). Now: MAILBOX where offered,
the render thread paced to two frame starts per refresh, one frame in flight while pen input
arrives, camera and cursor latched with the patches; FIFO fallback; `--present-mode`, `--pace-hz`
test switches; benchmark JSON gains a `pacing` block. Release, RTX 5070 Ti, 120 Hz, three clean
runs each, p95 ms (pen sample to frame submitted):

| Must | Before | After | After, paced as 60 Hz |
|---|---|---|---|
| M2 `--bench-stroke 5000000` (16) | 24.0 / 24.0 / 29.8 FAIL | **9.3 / 9.2 / 9.2 PASS** | 13.5 / 13.2 / 13.6 PASS |
| M4 `--bench-paint 1000000` spacing 0.1 (32) | 28.0 / 32.0 / 32.2 FAIL | **5.9 / 5.7 / 6.1 PASS** | 10.2 / 10.0 / 10.1 PASS |
| M4 spacing 0.25 | 28.4 / 30.0 / 27.7 | 5.6 / 5.6 / 5.6 | |
| M1 `--bench-render --bench-generate 20000000` (>= 30 fps) | 568.8 fps off screen, 60.3 on | 568-572 off, 108.7-109.8 on PASS | |

Undo bit-exact and 0 validation errors in every run. FIFO-only platforms keep the old latency
(forced FIFO: stroke p95 29.9-30.8 at 120 Hz, TD-066). TD-066..TD-068 logged.

**Review fix pass (2026-10-10).** B1: the pacing wait overslept to about 15 ms on Windows without a
1 ms timer request (NVIDIA's driver had made one for us); the render thread now holds
`timeBeginPeriod(1)` while self-paced frames are due and drops it a second after the last frame
(`tests/platform/timer_resolution_test.cpp`: 4.17 ms waits, median 5.2 ms held, 15.1 ms not). The
benchmarks' pen now ticks from a high-resolution waitable timer, so they no longer raise the
resolution themselves. Also: FIFO when a surface allows fewer than three images, the dirty-upload
smoke no longer asks for its own frames, `--bench-screen`, the refresh rate follows a screen change,
benchmark records capped (TD-068 resolved). On the real 60 Hz screen (release, three clean runs, p95):
stroke 12.7 / 18.2 / 12.6 ms (the 18.2 run's worker part doubled; three more runs 12.7 each), paint
10.1 / 10.0 / 10.1 ms; at 120 Hz stroke 8.5-8.7, paint 5.4-6.1; forced FIFO at 60 Hz stroke 20.3-21.1
(TD-066). 20 M triangles: 592.5 fps off screen.

**TD-062 resolved** (`cumadh_smoke_dirty_upload` failing on Linux lavapipe release): a harness race, not
a dropped patch. The 'partial' step failed if its first 50 ms poll found no patch recorded yet; the
poll's render-thread job runs before the frame that records a patch queued with it, and lavapipe
takes longer than a poll per frame. The step now waits up to three presented frames (asking for
frames meanwhile). Linux release, lavapipe under Xvfb (MAILBOX offered there too), this branch: old
check 3 of 7 runs fail (the reported rate), new check 7 of 7 pass. A posted patch always sets the
frame request and is latched into the next frame recorded; pacing delays a frame by at most half a
refresh, never indefinitely.

Verified (Windows MSVC, one build each): non-GPU **673/673** (3 new `[frame-pacer]` tests); GPU 36/36
serially (`cumadh_smoke_tutorial` failed once on its keyboard/panel checks as the first test while the
desktop was shared, then passed twice alone); key smokes again with synchronization validation
enabled (`VK_LAYER_ENABLES`): pass, 0 errors; clang-format clean; files under 800 lines.

### M6 review (2026-10-10)

Verdict: M6 closable for a 1.0 Windows build once B1 is fixed. One fix pass:

- **B1** `cumadh.exe` had no version resource (lab detection by file version failed): `cumadh.rc.in`
  configured from the project version; `package_windows.py` and `msi_smoke.ps1` check it.
- Tutorial scene opened modified: now unmodified until the first edit (`cumadh_smoke_tutorial`).
- Recovery **Discard** deleted every copy unasked: now the selected copy after a confirmation
  (`cumadh_app_tests` [recovery]).
- Orphan autosaves were deleted silently once their file was saved: now offered, marked "older
  than your saved file"; only a marked copy over 30 days old is deleted unasked (ADR-028
  amendment, guide, LESSON-ARCH-013).
- User guide: upgrade order, autosave and crash folders, internal citations removed.
- TD-057..TD-060 logged.

Verified (Windows MSVC debug, one build): non-GPU **670/670** (4 new recovery tests; Blender
check skipped), GPU **36/36** serially; clang-format clean; files under 800 lines.
`tools/package_windows.py`: `dist/Cumadh-0.0.1-x64.msi` (16 093 184 bytes, SHA-256
`EA58DA1BE37E737D51033658756AE9A9F5A12ED5E1805A24D61DB43063E82033`), cumadh.exe file version
0.0.1.0; `tools/msi_smoke.ps1`: **PASS**.

| PRD M6 must | State |
|---|---|
| 1. Fresh Windows 11 image: silent install, launch, sculpt, save, reopen, scripted | Scripted smoke (`msi_smoke.ps1`) passes on the dev machine; the fresh-image run is open (TD-023) |
| 2. macOS notarisation; launches on Apple silicon and Intel | User-side Mac run (TD-035) |
| 3. Every M0-M5 must still passes | Final regression pass (backlog) |
| 4. Usability: tutorial without docs, n >= 3 | User-side |

### M6 final build slice (on `m6`, 2026-10-10)

`m6-dispimport` merged (its LESSON-TEST-038 is now LESSON-TEST-041; `.ts` and `hotkeys.md`
refreshed). **Autosave guard:** `sceneChangeRefused` also refuses while a displacement map
imports (`MainWindow::displacementImport()`); `cumadh --smoke-project` asks for an autosave mid-import
(deferred, then taken). **Preferences > General:** Colour theme (System/Light/Dark, live, Qt's
colour scheme request; the viewport keeps its own colours) and Length units (cm/mm/m/in, display
and entry only; one scene unit = 1 cm, as FBX export declares) for the clipping planes and
Extract Texture Maps' distances. A theme switch left style-sheeted labels unreadable (LESSON-UI-015),
fixed. **§8 Tab:** View > Next Tool Tray, viewport-only; Ctrl+Tab leaves the viewport. Crash files
numbered, not clock-ordered. Verified (Windows MSVC debug, one build): non-GPU **666/666**
(Blender check skipped), GPU **36/36** serially (`cumadh_smoke_freeze_scale2` passed this time);
clang-format clean; files under 800 lines; `tools/package_windows.py`: `dist/Cumadh-0.0.1-x64.msi` (15.4 MiB); `tools/msi_smoke.ps1`: **PASS**. Open: TD-055 (theme fallback palette unrun off
Windows), TD-056 (window grabs show the viewport blank).

### M6 integration: autosave and tutorial merged into `m6` (2026-10-10)

`m6-autosave` merged (its lessons became LESSON-TEST-038..040), its review fix pass applied
(below), then `m6-tutorial` merged; TD-040 (guide's autosave text) and TD-044 (`main.cpp` split
into `smoke_cli.*` and `smoke_runs.*`) resolved; "§6" removed from the Extract Texture Maps UI.
Verified (Windows MSVC debug, one build): non-GPU **644/644** (610 + 9 autosave + 17 tutorial +
8 fix-pass tests; Blender check skipped as before), GPU **35/36** serially (`cumadh_smoke_freeze_scale2`
fails as before, TD-017); clang-format clean; no source file over 800 lines.
`tools/package_windows.py`: `dist/Cumadh-0.0.1-x64.msi` (15.3 MiB); `tools/msi_smoke.ps1`: **PASS**.

### M6 slice 4: user guide, Help menu, first-run tutorial (`m6-tutorial` from `m6` 6a72cac, 2026-10-09; merged into `m6` 2026-10-10)

ADR-030. **User guide** `docs/user/` (index, getting started, sculpting, levels and layers,
painting and materials, map extraction, remesh and UVs, saving/exporting/recovery,
preferences, troubleshooting, hotkeys, plus the existing install and Mudbox pages), shown in
the app by **Help > User Guide** (F1) and **Help > Hotkeys** (a non-modal `QTextBrowser`
window), installed to `<exe>/docs`, `Cumadh.app/Contents/Resources/docs`, `share/cumadh/docs`.
`docs/user/hotkeys.md` is generated (`cumadh --write-hotkeys-doc`) with a column against
MUDBOX_PARITY §8; ctest `cumadh_hotkeys_doc_is_current` keeps it current. **First-run tutorial**:
on the first launch without a file (flag `tutorial/firstRunDone` in `preferences.ini`) and from
**Help > Start Tutorial**, the tutorial head (`assets/tutorial/tutorial_head.obj`,
`tools/gen_tutorial_scene.py`, with UVs) and a dockable Tutorial panel with eight steps, each
detected from real app state; Back, Skip Step, Restart. Verified (Windows MSVC debug, one
build): non-GPU **627/627** (17 new: `cumadh_app_tests` and the hotkey-sheet check), GPU **34/35**
(new `cumadh_smoke_tutorial` passes; `cumadh_smoke_freeze_scale2` fails as before, TD-017);
clang-format clean; `tools/package_windows.py` built the MSI (15.3 MiB) with `docs/` and
`assets/tutorial/` staged, and the staged release copy passes `cumadh --smoke-tutorial` with the guide
read from its own `docs/`. **The user's check:** the M6 usability must (a Mudbox user finishes the
tutorial unaided, n ≥ 3) on the Windows build. Open: TD-041 (guide in Irish), TD-042 (no
screenshots), TD-043 (tutorial text names default keys). TD-040 resolved at the merge (the guide's
autosave text now matches the UI).

### M6 autosave slice: autosave, crash recovery, migration hook (ADR-028; `m6-autosave` from `m5`, merged into `m6` 2026-10-10)

PRD M6 deliverables "`.cumadh` ... versioned schema and migration hook" and "Autosave + crash
recovery".

- **Migration hook:** older manifests go through `io/project/project_migrate.h`'s step chain
  before the reader sees them; v1 to v2 is the first step (drops `uvControls`, keeps
  `guideCurves`). Tests `[migrate]` (5 cases).
- **Autosave:** Preferences > General (on, 5 min, 1-60, or off). Only when the scene changed
  and differs from its file; copy on the UI thread under the mesh lock, written on its own
  thread with Save's own writer into `<data>/autosave/<session>/<scene>/`, last 3 kept; undo
  and the modified mark untouched; status bar only. **Measured** (headless, debug,
  `[.autosave-timing]`): 6.3 M vertices at level 7, copy (the mesh-lock hold) **15.2 ms** for
  100.7 MB, write **2.33 s** (75.9 MB file). In the app, small scene: 0.11 ms / 2.4 ms.
- **Crash recovery:** a `QLockFile` session marker; a later start offers orphaned copies
  newer than their files in a non-modal prompt (Recover / Discard / Later); Recover opens
  "<name> (recovered)", unsaved, no file. Checked by hand in a scratch profile (`--profile`):
  the prompt shows over the window with its note and the three buttons, Recover the default.
- **Crash handler:** Windows minidump to `<data>/crashes/` (dbghelp), POSIX text report
  (TD-030). TD-003 resolved: `cumadh_crash_recovery` (no GPU) and `cumadh_smoke_autosave` (gpu)
  crash a first process and recover in a second.
- **New debt:** TD-030 (POSIX: no minidump, unrun), TD-031 (abort/terminate give no dump),
  TD-032 (paint copied as whole images under the lock). Lessons LESSON-TEST-038..040 (036..038 on the branch; renumbered at the merge).

**Review fix pass** (2026-10-10, one pass): B1 (a queued write finish after shutdown crashed the
exit) fixed with a generation number, reproduced in `cumadh_smoke_autosave`; F1 temp file flushed
before the rename and recovery falls back to older copies (`cumadh_crash_recovery_torn`); F2
autosaves numbered per folder, not named by the clock (`cumadh_app_tests`); F3 brush presets and
user alphas honour `--profile`; F4 status-bar note when the marker cannot be taken; F7 the real
reason a paint copy failed. Logged: TD-045 (F5), TD-046 (F6). Lessons LESSON-API-010, LESSON-BUG-011.

**Verified on the branch** (work desktop, Windows MSVC debug, one build): non-GPU **619/619** (`-LE gpu -j 8`;
610 plus 9 new; Blender check skipped as before); GPU **32/33** serially (31 plus `cumadh_smoke_autosave`), the one failure `cumadh_smoke_freeze_scale2`
as before (TD-017). clang-format clean; every
changed source under 800 lines.
### M6 slice: displacement map as a sculpt layer (`m6-dispimport`, merged into `m6` 2026-10-10)

User decision 2026-10-10: close the cheapest Mudbox migration gap (TD-039; MUDBOX_PARITY §6
"Displacement Map → Sculpt Layer", a must there). ADR-031. **Mesh > Import Displacement Map as
Layer…**: a scalar or vector displacement map (EXR/TIFF/PNG, one image or a UDIM set, read within
a 4 GiB budget checked from the headers, `io/image/image_tiles.h`) applied to a level as a new,
current sculpt layer (`bake/displacement_layer.h`): read per corner against the surface it was
extracted against (the "made on" level subdivided by Cumadh's Catmull-Clark), (value − midpoint) ×
scale, decoded in ADR-017's spaces in the corner's frame, seams averaged; one undoable command
after a cancellable job. Re-importing Cumadh's own maps onto the same base: absolute tangent max
**0.0062 %**, RMS 0.0018 % of the diagonal (object and scalar alike; relative tangent 0.33 %, per
triangle by design, LESSON-ARCH-012); undo/redo bit for bit. `cumadh --smoke-project` imports the
map it extracted (frames saved with `--smoke-output`; looked at: the layer's detail shows, undo
restores the frame). `docs/user/migrating-from-mudbox.md` now leads with the real workflow
(level-0 OBJ + map, add levels, import). Verified (Windows MSVC debug, one build): non-GPU
**622/622** (12 new), GPU **33/34** (`cumadh_smoke_project` with its new steps passes; `cumadh_smoke_freeze_scale2` fails as before, TD-017); clang-format clean. Open: TD-050 (no memory estimate for the target
surface), TD-051 (no channel swizzle for non-Mudbox maps), **TD-052 (no Mudbox-written map
checked yet)**; TD-039 narrowed. At the merge: `.ts` files refreshed, `hotkeys.md` regenerated,
the branch's LESSON-TEST-038 renumbered LESSON-TEST-041.

### M6 slice 3: macOS DMG, Linux AppImage, `.mud` decision (on `m6`, 2026-10-09)

ADR-029. **Written, not yet run on a Mac or built on Linux** (no Mac here; CI paused): the user
runs the macOS scripts with their Apple ID (user decision 2026-10-09). macOS: `cmake --install`
assembles `Cumadh.app` (`cmake/CumadhInstallMacOS.cmake`, `packaging/macos/`: dylibs by runtime
dependency set, `fixup_bundle.cmake`, the Vulkan loader + MoltenVK from the LunarG SDK or
Homebrew with Cumadh's ICD manifest, `QT_VULKAN_LIB` set by the platform layer);
`tools/package_macos.sh` builds one DMG per architecture (arm64, x86_64; packaging triplets for
macOS 14), signs with a Developer ID under the hardened runtime, notarises, staples, verifies
(`--ad-hoc` and `--dry-run` for tests). Linux: FHS install tree (`cmake/CumadhInstallLinux.cmake`,
`packaging/linux/`) and `tools/package_linux.sh` (linuxdeploy, system Vulkan loader). Icons for
both from `tools/gen_icon.py`; assets found in all three layouts. `.mud` import: not feasible from
public knowledge; `docs/user/migrating-from-mudbox.md`. User docs `docs/user/install-macos.md`,
`install-linux.md`. Verified here: Windows debug build, non-GPU **610/610**, GPU **33/34 (cumadh_smoke_freeze_scale2 fails as before, TD-017)**;
`tools/package_windows.py` rebuilt the MSI (15.2 MiB) with an identical staged file list; the
macOS/Linux install rules run in a Linux container with stand-ins and fake Apple tools;
shellcheck, `bash -n` and bash 3.2 dry runs; plists/XML parse; clang-format clean. Open:
**TD-035** (macOS run, the M6 must), **TD-036** (AppImage build), TD-037 (licence texts per
package), TD-038 (Finder open of `.cumadh`), TD-039 (Mudbox migration gaps). **User decisions:**
bundle identifier `com.fiavaion.cumadh`; shipping the LunarG/Homebrew Vulkan libraries in the app;
the AppImage runtime's embedded libfuse (LGPL-2.1, aggregated, not linked).

### M6 slice 2: workflow smoke and fresh-image kit (on `m6`, 2026-10-09)

`cumadh --smoke-workflow <mesh> --smoke-output <dir>` (import, Shift+D x2, three Sculpt strokes
through the stroke worker, Save, fingerprint of every level, close the window) and
`cumadh --smoke-workflow-reopen <dir>/workflow.cumadh` (a second process opens it on the command-line
`.cumadh` path and compares): ctest `cumadh_smoke_workflow` + `_reopen` (gpu, a fixture pair) and
`tools/msi_smoke.ps1` on the installed copy: **PASS**. Fresh-image kit
`packaging/windows/sandbox` (`prepare_kit.ps1`, `.wsb`, `run_fresh_image_smoke.ps1`): PASS run
from outside the checkout here; Windows Sandbox is off on this desktop (no restart taken), so
TD-023 is narrowed to the run on a fresh lab image. Verified (Windows MSVC debug, one build): non-GPU **610/610**, GPU **33/34** (the 2 new tests pass; `cumadh_smoke_freeze_scale2` fails as before, TD-017); clang-format clean. MSI rebuilt: `dist/Cumadh-0.0.1-x64.msi`, 15.2 MiB.

### M6 slice 1: Windows installer (`m6-installer`, merged into `m6` from `m5` 3553420, 2026-10-09)

Unsigned per-machine MSI (user decision 2026-10-09; signing is TD-024), ADR-027:
`python tools/package_windows.py` builds release, stages with `cmake --install`
(`cmake/CumadhInstall.cmake`: DLLs by `RUNTIME_DEPENDENCY_SET`, Qt's two plugins + `qt.conf`, the
VC++/OpenMP runtime app-local, assets, `licenses/`) and runs WiX 5 (`packaging/windows/cumadh.wxs`)
into `dist/Cumadh-0.0.1-x64.msi` (15.2 MiB). Start-menu shortcut, `.cumadh` file type (a `.cumadh`
argument now opens the project, `main.cpp`), Add/Remove Programs icon (`tools/gen_icon.py`, also
embedded in `cumadh.exe`). `tools/msi_smoke.ps1` (elevated): silent install, the installed app's
`--smoke`, `--smoke-render`, `--smoke-concurrency`, `--smoke-tablet`, `--smoke-project` with a
minimal PATH, silent uninstall: **PASS** on the work desktop. Not yet: a clean lab image
(TD-023; the single run is slice 2). Lab IT doc: `docs/user/install-windows.md`.

### M5 review (2026-10-09)

**Verdict: M5 is closable; no blockers.** One follow-up was promoted to a blocker and fixed:
a remesh of a surface with no area (every vertex on one line) made QuadriFlow split edges
until memory ran out, and Cancel could not stop it. The remesh now refuses a surface of area
at most 1e-10 x diagonal^2, and QuadriFlow's set-up throws on a zero target length and past
64 x (area / target^2 + input triangles) edge splits (`third_party/quadriflow/README.cumadh.md`);
`cumadh_remesh_degenerate_input` (60 s timeout) times out on the old code. Also fixed: guide
curves read on the UI thread without the mesh lock, and the Auto UV masks missing from the
open's memory account. Logged: TD-021 (QuadriFlow memory guard), TD-022 (the 30 s must in
ctest); `cumadh_smoke_freeze_scale2` on this desktop amended into TD-017.

| PRD M5 must | Result | Evidence |
|---|---|---|
| 1. 2 M-tri scan to 20 k quads < 30 s; >= 98 % quads; no non-manifold | **PASS** | `cumadh_remesh_bench`, release, work desktop (Ryzen 7 9850X3D): quad remesh 9.4-10.1 s, 10.5-11.4 s with reprojection; 20 228 quads, 0 triangles, 0 non-manifold edges |
| 2. Guide curves steer edge flow (golden, reviewer sign-off) | **PASS** | user sign-off 2026-10-09; `cumadh_smoke_guides` guards the signed-off pair |
| 3. Reprojected detail < 0.2 % of the diagonal | **PASS** | max 0.00491 %, mean 0.000261 % against the full 2 M source |
| 4. Auto UV of the test head | **PASS** | `Auto UV of the test head…` test: zero overlaps, stretch <= 1.05 x stock xatlas, mirrored halves within 1e-6 |

Open user decision: whether the 30 s must includes reprojection is moot on lab-class
desktops (11.4 s with it) and still open for the dev laptop (27.0-30.5 s with it).

**Verified** (work desktop, Windows MSVC debug, one build): non-GPU **610/610** (`-LE gpu -j 8`;
608 plus the two new tests; the Blender check skipped as before); GPU **31/32** serially, the
one failure `cumadh_smoke_freeze_scale2` timing out in step 0 as before the fix pass (TD-017).
clang-format clean; every changed source under 800 lines.

### M5 on `m5`: guide curves merged (2026-10-09)

`m5-guides` merged into `m5` with `--no-ff`: `m5` now holds all of M5's slices (remesh, Auto UV,
decimation, guide curves). **PRD M5 must "guide curves steer edge flow": PASS**, on the user's
sign-off of `tests/golden/guides_off.png` / `guides_on.png` (2026-10-09; goldens unchanged by
the merge). All four PRD M5 musts now read PASS (the remesh-time and UV-stretch readings
still wait on the user's decisions); next is the end-of-M5 review.

Merge notes: the guide-curve debt is TD-018..TD-020 (TD-015..017 were taken on `m5`); the
guides lessons LESSON-API-008 and LESSON-TEST-032 became LESSON-API-009 and LESSON-TEST-034
(the numbers were taken on `m5`); ADR-026 was free. The `.cumadh` file stays at format version 2
and carries both optional per-object keys, `uvControls` (ADR-025) and `guideCurves` (ADR-026).

**Verified** (work desktop, Windows MSVC debug, warnings as errors; one configure and build):
non-GPU **608/608** (`-LE gpu -j 8`; the Blender import check skipped as before), with a new
case `Guide curves and Auto UV controls on one object both survive a round trip`. GPU **30/32**
serially, then: (1) `cumadh_smoke_guides` failed the same way every run under ctest (guides_off
mean 4.8) and passed exactly (mean 0.000) when started by hand: edb4095 set
`QT_ENABLE_HIGHDPI_SCALING=0` for it but the goldens (e633078) were taken at scale 1.5
(1200 x 900, reduced to 600 x 450). Fixed in the next commit by pinning the test (and
`tools/regen_golden.py guides`) to scale 1.5 with HiDPI scaling off, so the signed-off images stay
valid on any screen. (2) `cumadh_smoke_freeze_scale2` times out in step 0 (no swapchain) on this
desktop, alone too, **and on the pre-merge `m5` (cd237b6) built here**: `QT_SCALE_FACTOR=2` on
top of the 150 % screens (three monitors, one portrait); with HiDPI scaling off it runs and fails
TD-017's way ('by-curvature' 0.48 %). Not caused by the merge; open for the end-of-M5 review.
Merge fix: `SceneObject` gained a constructor on `m5-guides`, so the v2 reader sets `uvControls`
after constructing. `.ts` regenerated with `update_translations` (1 356 texts, 25 new).
clang-format clean; every source under 800 lines.

### M5 slice 3b: guide curves (ADR-026; branch `m5-guides` on `m5-remesh`, 2026-10-03, merged 2026-10-09)

Mesh > Guide Curves (Cumadh extension, PRD M5): Draw Guide Curves (a mode; Ctrl erases), Clear
Guide Curves, Show Guide Curves. Curves are stored per object, anchored on the base (face, child
quad, point), so they hold on every level and move with sculpting; drawn on the stroke worker
with Mirror (all four kinds), undoable, drawn as an orange overlay; saved in `.cumadh` under the
optional key `guideCurves` (`GUID` blob, sized from the manifest, ADR-020's bounded reading).
Remesh dialog: "Follow the guide curves" and "Density along curves" (1-4 x). Constraints:
QuadriFlow orientation constraints, hard on half a quad, carried up its hierarchy, eased out to
two quads (Instant Meshes' method, no code copied). No new dependency.

**PRD M5 must "Guide curves visibly steer edge flow on the test head (loops around eyes/mouth) —
visual golden test with reviewer sign-off": PASS, signed off by the user on 2026-10-09.** The
pair `tests/golden/guides_off.png` and `tests/golden/guides_on.png` (the generated test head,
`makeTestHead`, remeshed to 10 000 quads without and with loops drawn round its eyes and mouth
through the pen path; wireframe with the curves over it): in `guides_on.png` the edge loops
circle the eyes and the mouth; two fan-shaped high-valence vertices above the eyes
(TD-019). Measured proxy (mean folded angle between new edges within half a quad of the
curves and the curves; a uniform spread is 22.5):

| Run | Without guides | With guides |
|---|---|---|
| `[guides]` headless, 80-cell head, 10 000 quads | 22.0 deg (35 % within 15 deg) | **12.6 deg (69 % within 15 deg)** |
| `cumadh --smoke-guides`, curves drawn through the pen path | 22.0 deg | **16.7 deg** |

The figure moves by several degrees with small input changes (QuadriFlow's integer solve:
13.6-19 on near inputs while tuning), so the tests check a margin (with < 0.85 x without), not a
value. Steering needs a loop about seven quads across; at 2 000 quads the field turns but the
quads do not (TD-019). Remesh time with guides 24.0 s against 23.7 s without (headless,
debug, QuadriFlow optimised): no measurable cost. Curve density 3 x: edges near the curves 0.067
against 0.086.

**Left**: TD-018 (curves do not follow the object through a remesh or Delete Lower Levels;
undo brings them back), TD-019 (fans, small loops), TD-020 (one-pixel overlay); TD-016's loop
snapping (owned by "the guide-curves slice") was not done: guides are orientation constraints,
not loops placed exactly on the curves, so TD-016 now waits for M6 with TD-019.

### M5 on `m5`: slices 1 and 2 merged, integration fixes, slice 3a decimation (2026-10-03)

`m5` holds remesh (slice 1, ADR-024) and Auto UV (slice 2, ADR-025), merged with `--no-ff`;
guide curves are being built in a worktree off `m5-remesh` and are not here yet.

**PRD M5 musts, as of this merge** (`cumadh_remesh_bench`, release, Ryzen 7 5800H laptop, 8 cores /
16 threads, 32 GB; not quiet: 26-43 % CPU from other processes, WSL/Docker and a long-running
Python, during the runs):

| PRD M5 must | Result | Evidence |
|---|---|---|
| 2 M-tri scan to 20 k quads in < 30 s | **PASS**: quad remesh 24.0, 27.6, 24.4 s in three runs (of which decimation 3.6, 3.1, 2.9 s); with reprojection 27.0, 30.5, 27.4 s | pre-coarsening (ADR-024 amendment): the 2 M triangles decimated to 200 k, QuadriFlow solves on 576 k faces instead of 2.03 M (max flow 5.2 s instead of 12) |
| output >= 98 % quads; no non-manifold edges | **PASS**: 100 % (20 228 quads, 0 triangles), 0 non-manifold, 0 boundary edges | bench; `[remesh]` tests |
| reprojected detail < 0.2 % of the diagonal | **PASS** against the full 2 M source: max 0.0049 %, mean 0.00026 % | bench; the 60 k test now runs with pre-coarsening (`coarsenedTriangles == 15 000`) and still measures against the full source |
| guide curves steer edge flow | not here | the guide-curve slice (worktree) |
| Auto UV of test head | **PASS** | slice 2, below |

**Decimation (PRD M5 "Decimation (quadric) for export"; `src/remesh/decimate.h`)**: Garland-
Heckbert quadrics with half-edge collapses (kept vertices unmoved, UVs taken from their own
chart, `sourceVertex` for per-vertex data), in passes cheapest first; open borders, UV seams and
optionally the frozen region's border are chains a vertex moves only along; link condition,
duplicate-triangle and normal checks keep it manifold. 2 M -> 200 k triangles in 2.9-3.6 s
(release). Used by File > Export ("Decimate to N % of the triangles": a decimated copy, the
scene unchanged, per-layer files on the same triangles) and by the remesher's pre-coarsening
(10 triangles per target quad when the source has over four times that). No new dependency.

**Integration fixes**: (a) `MultiresMesh::uvGeneration` came from a per-mesh counter, so a
remeshed mesh's first Auto UV matched the old mesh's and paint's UV-coverage cache could be
reused: now one process-wide atomic counter (every construction, copy and `setBaseUvs`);
tests `A remeshed mesh given Auto UVs has a UV generation no earlier mesh had` and `A copy
of a multires mesh gets a UV generation of its own` fail on the old code (1 == 1, 0 == 0).
(b) `cumadh --smoke-remesh` now goes on after the remesh: Auto UV, a new Diffuse channel, a red
dab (seen in the frame: one round dab where the stroke went), then Undo through the dab (frame
equal to before it), Auto UV and the remesh (the old mesh and its own paint back). LevelController's
whole-mesh and layer commands share one `uploadWhole` helper.

**Verified**: Windows MSVC debug, warnings as errors: one full build after everything, then ctest: non-GPU **596/596** (`-LE gpu -j 8`; 7 `[decimate]` cases, the two UV-generation cases and the export decimation case among them), GPU **30/31** serially: `cumadh_smoke_freeze_scale2` failed once ('by-curvature': the picture did not change, 0.44 %) and passed alone; it and `cumadh_smoke_freeze` are flaky on this machine, **on the pre-merge commit fc218c3 too** (2 of 10 runs there, 2 of 10 here, a 0.1-0.16 % frame difference in a "same picture" step): TD-017. `cumadh_smoke_remesh` (with the new Auto UV / paint / undo steps) and `cumadh_smoke_project` (export dialog keyboard check with the new controls) pass; frames looked at. Release: `cumadh_remesh_bench` 3 runs above. clang-format 23 on every changed source; every source under 800 lines (decimate.cpp 715). `.ts` regenerated (1 334 texts).

**Not done / left**: guide curves (other slice); Mesh > Decimate as a menu command (export
covers the PRD's "for export"); vcomp140.dll must ship with M6's installer; on macOS QuadriFlow
is single-threaded (TD-015), so the 30 s must is unmeasured there.

### M5 slice 1: remesh and reprojection (ADR-024; branch `m5-remesh`, 2026-10-03, merged)

Mesh > Remesh… (Cumadh extension, PRD M5): QuadriFlow vendored in `third_party/quadriflow`
(BSD-3-Clause-LBNL, not Apache-2 as RESEARCH said; no Boost, no `exit()`, no minisat;
`README.cumadh.md`, `patches/cumadh.patch`), `src/remesh` (`cumadh_remesh`, headless and in the
isolation checks): options (target quads, adaptive density, sharp edges, World/Local
symmetry, keep the frozen region as a boundary, source level, levels to rebuild),
reprojection of the source level's detail onto new multires levels through the bake's ray
casting correspondence, one undoable whole-mesh swap with the paint riding along, a
cancellable background job, the dialog and `cumadh --smoke-remesh`. New dependency: Eigen
(vcpkg `eigen3` 5.0.1, MPL-2), plus LEMON headers (BSL-1.0) and Blender's MIT
Boykov-Kolmogorov header vendored with QuadriFlow (RESEARCH §5).

**PRD M5 musts this slice owns** (`cumadh_remesh_bench`, release, Ryzen 7 5800H laptop, 8 cores /
16 threads, 32 GB, quiet but for other agents' idle processes; the generated 1 997 568-triangle
scan, `tests/remesh/remesh_test_meshes.h`, to 20 000 quads):

| PRD M5 must | Result | Evidence |
|---|---|---|
| 2 M-tri scan to 20 k quads in < 30 s | **NOT MET in slice 1, met since with pre-coarsening (above)**: quad remesh 31.1, 31.2, 31.8, 32.3 s in four quiet runs (+2.3 s reprojection) | the stages: Initialize 3.5 s, orientation 1.5, positions 6.1, index map 19.7 (of which the integer max flow 10.6: its second, whole-graph Boykov-Kolmogorov step 9.1 s; final position pass 5.0) |
| output >= 98 % quads | **PASS**: 100 % (18 828 quads, 0 triangles) | bench; `[remesh]` tests |
| no non-manifold edges | **PASS**: 0 (and 0 boundary edges, 0 flipped) | bench; `[remesh]` tests |
| reprojected detail differs from source < 0.2 % bbox diagonal | **PASS**: max 0.0054 %, mean 0.0003 % (both ways, nearest points; top level 1.2 M faces) | bench; test `Reprojected detail differs ... less than 0.2 % ...` (60 k triangles: max under 0.2 % while the same levels without detail miss by more than 0.5 %) |

**The time must (resolved by slice 3a's pre-coarsening, above).** From 106 s (QuadriFlow as upstream, one thread) Cumadh's
changes reached 31-32 s: OpenMP for the field solves (58 s), SimplicialLLT instead of SparseLU
under `EIGEN_MPL2_ONLY` (35 s), the two-step flow (31 s). Tried and rejected, measured: LEMON
Preflow (wrong quads), Dinic (index map 70 s), a widening region cascade (37 s), reusing the
final pass's symbolic analysis (no gain). What would meet it: (a) coarsening the 2 M-triangle
input to the density QuadriFlow works at for 20 k quads (it subdivides a 200 k input up to
541 k) before the solve; that is mesh decimation, which PRD M5 schedules as its own deliverable
and the brief kept out of this slice; (b) a faster Boykov-Kolmogorov (compressed rows instead
of a vector per vertex; uncertain gain); (c) judging the must on the lab's desktop hardware.
On macOS QuadriFlow runs on one thread (TD-015), so a Mac is further off.

**ADR-024 decisions** (layers, freeze, masks, paint): sculpt layers are flattened (the new levels
reproduce the source level with its visible layers; TD-014 for per-layer); the freeze mask is
carried (sampled at the new base, inherited up the levels); paint is taken off with the old
mesh because the new one has no UVs (the UV slice's unwrap gives it UVs); one undo step brings
everything back. The dialog's note says so; a question names what would be lost first.

**Options, measured** (`[remesh]` tests): symmetry gives exactly mirrored vertices and faces with
a closed seam; sharp edges put the box's corners within 0.014 quad sides of a vertex (0.10
without); the frozen border is followed within 0.06 quad sides on average, 0.16 at worst (0.18 /
0.55 without; not exact on curved borders, TD-016); adaptive density makes quads along a box's
edges 0.57 of the faces' in area (1.0 without; QuadriFlow's own adaptive mode changed nothing,
LESSON-API-007).

**Seen in the app** (`cumadh --smoke-remesh --smoke-output`, debug, validation layer on): the
dialog (every field labelled), a Diffuse channel and a bump on a sphere, Remesh (866 quads, 0
triangles, 2 levels; the new level 2 differs clearly from the old in 0.03 % of the frame), the
new base's wireframe looked at (clean quads, edge flow bending round the bump), undo and redo
pixel for pixel with the paint going and coming back.

**Verified**: Windows MSVC debug, warnings as errors: one configure and full build, then ctest: non-GPU **570/570** (`-LE gpu -j 8`, 16 `[remesh]` cases and `cumadh_remesh_bench_small` among them), GPU **29/30** serially: `cumadh_smoke_multires` timed out in its step 16 after 243 s while the machine was loaded (other agents' processes), then **passed alone in 116 s** unchanged; `cumadh_smoke_remesh` passed. Release: `cumadh_remesh_bench` as above. clang-format 23 on every
changed source; every source under 800 lines. `.ts` refreshed (1 243 source texts, 50 new).

**Not done / left**: guide curves (the next slice; `FieldConstraints` is its hook); the vcomp140.dll OpenMP runtime must ship with M6's installer (the VC++ redistributable
has it); Irish strings untranslated as before.

### M5 slice 2: Auto UV (ADR-025; 2026-10-03, branch `m5-uv`, merged)

xatlas (MIT, vendored with a light fork, `third_party/xatlas/FORK.md`) in a new headless
`src/uv` (`cumadh_uv`): auto unwrap, protect/attract and seam masks painted with the Freeze
brush (Mesh > UV), symmetry unwrap (ADR-012's topological mirror), packing with a margin
into N UDIM tiles, one undoable command run as a cancellable job, the view-only UV Layout
panel, `.cumadh` format version 2 (`uvControls`; v1 files still open), `cumadh --smoke-uv`.

| PRD M5 must (this slice's) | Result | Evidence |
|---|---|---|
| Auto UV of test head: zero overlapping charts, stretch within xatlas defaults, symmetric halves mirrored when symmetry is on | **PASS** | `tests/uv` "Auto UV of the test head..." (head proxy, 2 610 faces): 0 overlapping pairs of 3 788 UV triangles, stretch L2 1.0067 vs stock xatlas defaults 1.0078 (Linf 2.21 vs 7.48); "Symmetry unwrap gives the test head mirrored halves, posed or not": 0 overlaps, every face's mirror within 1e-6 of the reflection, L2 1.0083 (1.0078), posed 1.048 (1.004, within the 5 % allowed) |

Also measured: margins 2 / 5 / 8 texels at 1 k left at least 4.0 / 8.1 / 10.2; 4 UDIM tiles
doubled the texel density of 1 (194 -> 384 per unit); crown protect / attract moved the seam
length there from 7.4 to 3.2 / 11.5; a painted seam's 30 edges all cut; undo and redo
bit-exact on every level. Timing (debug build, xatlas optimised): 3.9 s for the test head at
2 k, mostly the packing's density search; 0.6 s for the smoke's 600-face head at 1 k.
`cumadh --smoke-uv` (seen: frames and UV Layout pictures in the smoke output) passes.
Open: TD-012 (paint is kept, not transferred, after a confirmation), TD-013 (a paint
channel's display tiles do not grow with a re-unwrap). Not done: guide/QuadriFlow work is the
parallel remesh slice's.

### M4 review fixes (2026-10-03)

The independent M4 review's verdict was "not mergeable": three blockers and eight follow-ups.
All fixed except where noted; each with a test that fails on the old code (mutants below).

**PRD M4 acceptance, with the review's own numbers** (review of 0d41d68, release, RTX 3080
Laptop, viewport 1707 x 883; logs in the review's scratch folder):

| PRD M4 must | Result | Evidence |
|---|---|---|
| VDM from a known asset reproduces the surface in Cycles and Arnold within 0.5 % of the diagonal | **PASS** | review: Cycles max 0.0159 %, rms 0.0022 %; Arnold max 0.0306 %, rms 0.0111 % (`tools/vdm_validate.py`) |
| Normal map matches a reference bake within LSB tolerance | **PASS against a proposed threshold** | review: 99.983 % of interior texels within 1 LSB, max 4 LSB against Blender's bake. `vdm_validate.py` now fails below 99.9 % within 1 LSB or above 4 LSB: **a threshold proposed by the review for the user to confirm** |
| 8 k paint stroke latency <= 32 ms | **PASS** (GPU path, ADR-023) | review: p95 20.0 / 18.8 ms at spacing 0.1, 21.2 / 14.5 ms at 0.25 (CPU path 2269 / 2701 and 219 / 308 ms), undo bit-exact, 0 validation errors |
| Paint layers survive `.cumadh` save/load bit-exactly | **PASS** | `a project round-trips every level...` and `cumadh_smoke_paint` steps 9-12, on both paint paths |

**Blockers**

- **B1, hostile or large `.cumadh` exhausts memory: FIXED** (ADR-020 "Bounded reading", ADR-011
  amendment). Levels are estimated from the manifest's counts against the levels' memory
  budget before any is built (the review's 2 kB probe asked for 12 GB at level 13; now
  refused in milliseconds: "it needs about N GB of memory to open (level k of "q"), more than
  this machine allows (M GB: ...)"); levels past 32-bit indices are refused; the shown level's
  GPU memory is checked. Opening at a lower level is not offered (the higher levels' detail
  would be lost): refused instead. Every thread entry point catches what it throws
  (`core/math/run_catching.h`): `BackgroundJob` (open, save, export, map extraction), the
  stroke worker (strokes and jobs), render-thread paint jobs, texture and environment loads,
  the BVH builders' threads. Tests: `A project listing more levels than the budget allows is
  refused before any is built`, `A level the budget allows is still built and a level beyond
  it is refused by name`, `The shown level's GPU memory is checked against the GPU budget`, `A
  level past 32-bit vertex indices is refused without a budget`, `runCatching turns what a
  thread's work throws into a failure`, `A stroke that runs out of memory is ended with the
  failure and the worker goes on`; `cumadh --smoke-project` steps 'an open over the memory budget
  is refused' and 'a job that runs out of memory reports it' (a job that throws
  `std::bad_alloc` becomes an error message).
- **B2, the GPU paint budgets disagree: FIXED** (ADR-023 "Memory budget" amendment). One
  ledger (`paint/gpu_budget.h`): the caches reserve every pool growth in it, the engine its
  pyramids; tile pools stop at three quarters, masks a thirty-second short of the total; a
  refused growth changes nothing; a cache gives its pools back; budget refusals are reported
  as such ("This stroke needed more GPU memory than the paint budget; it was painted on the
  CPU."), and a refusal stops the channel's later works until a fresh one. The review's probe
  shape, `cumadh --bench-paint 1000000 --bench-strokes 10 --bench-spacing 0.25
  --paint-gpu-budget <total[:pool]>` (release): at 2048 (pool = budget, a 4 GB card), 512
  and 512:256 MB: **0 fallbacks, 0 refused jobs**, undo bit-exact, p95 23.3 / 13.9 / 18.7 ms;
  at 64 MB, where one 8 k stroke's ~125 MB cannot fit, each stroke falls back once with the
  budget message and 0 jobs are refused (the review: 290 refused at 64:64, 309 at 128:64).
  Tests: `GPU budget: ...` (4: the headroom and every byte back, two channels on one ledger
  and a refused growth, a stroke on a pool-equals-budget GPU and at pool = budget / 2, budget
  versus lost failures), masks released after a GPU stroke (in the stroke-vs-CPU test),
  `cumadh_paint_pool_equals_budget` (ctest, fails on any fallback or refused job).
- **B3, `cumadh_smoke_freeze` 'show-overlay' at DPR != 1: FIXED** (ADR-014 amendment). The freeze
  display is applied at start-up and on `VulkanViewport::scaleChanged`. `cumadh_smoke_freeze`
  passes at the native 150 % and `cumadh_smoke_freeze_scale2` (new ctest, `QT_SCALE_FACTOR=2`).
  Moving the window to another monitor at run time was not driven by a test (the signal path
  is the Qt one, `screenChanged` and `DevicePixelRatioChange`).

**Follow-ups**

- **F1, memory amplification from tiny files: FIXED.** Blobs are read at the size their head
  and the manifest call for (`ZipReader::readPrefix`/`readExact`; the review's 1 MB file with
  a 1 GiB `base.bin` is refused before allocating); paint images capped from their channel
  and decoded only at its side (`decodeImage(..., ImageExtent)`; the 69-byte PNG bomb is
  refused from its header); one running account for the open. Not bounded: `readImage` of a
  user's own texture file (any size is legitimate); a texture too large for memory is now
  reported as unreadable instead of ending the app.
- **F2, surviving mutants: FIXED**, all five killed, plus the review's 'level order
  unchecked' survivor (tests in `tests/io/project_limits_test.cpp`).
- **F3, `resendAll` mid-stroke and the cache freed under a stroke: FIXED.** Jobs queued while a
  stroke is open wait until it ends (`A job queued during an open stroke runs after the stroke
  ends and jobs keep their order`); a paint stroke shares ownership of its tile cache; the false
  comment is gone. A forced render-thread restart during a stroke in the real app was not
  added as a smoke: the worker test drives the same queue order deterministically.
- **F4, `touchedKeys()` unused: FIXED** (used: a fallback marks every touched tile dirty, so the
  CPU replay shows them again). `cumadh --smoke-gpu-paint`'s budget fallback now compares all 256
  blocks of the display with the document. Its mutant survives on the RTX 3080 and is
  equivalent there: the replay repaints every tile the GPU painted, and a touched-but-unpainted
  tile's GPU composite equals the CPU's bit for bit on this GPU (LESSON-ARCH-009).
- **F5, README: FIXED** ("submitted for display", 15-22 ms across both measurements, and what
  equality was checked: NVIDIA bit-exact, lavapipe within tolerance, other GPUs not measured).
- **F6: FIXED.** TD-005 resolved (the far plane follows the dolly out; `TECHNICAL_DEBT.md`).
  Ptex deferral and the GPU painting decision recorded in `notes/claude-project-profile.md`
  and here. The two UV rasterisers legitimately differ (bake: supersampled, conservative,
  double; paint: texel centres in float, mirrored bit for bit by the GPU shader): kept apart,
  documented in both headers. The material image cache evicts unused images past 1 GB
  (`core/image/image_cache.h`).
- **F7: FIXED, threshold PROPOSED for the user**: `vdm_validate.py` fails the normal map below
  99.9 % of interior texels within 1 LSB or above 4 LSB (the review measured 99.983 %, 4 LSB).
- **F8: FIXED, not run on a Mac**: `MVK_CONFIG_FAST_MATH_ENABLED=0` set by
  `platform::prepareVulkanEnvironment` before the Vulkan instance on macOS (ADR-023).

**Mutants: 32, 31 killed, 1 equivalent** (release; the executable deleted before each build,
"no test cases matched" a rig error; rig and logs in the session scratchpad `mutate.py`,
`mutate_app.py`). Headless (26): levels not planned, GPU budget unchecked, 32-bit limit
removed, out-of-memory reported as other, stroke worker unguarded (the test process ends:
the bug itself), blob size from the archive, image extent unchecked, paint entry uncapped,
paint layers not held, entry cap x1024, trailing bytes ignored, layer id = nextLayerId, level
order, corner = vertex count, block order, masks never released, no tile headroom, masks take
all, growth unreserved, cache keeps its reservation, budget failure reported as lost, abandon
keeps the pools, jobs run mid-stroke, far plane fixed, cache evicts held images, cache never
evicts. App (6): no start-up freeze refresh (`cumadh --smoke-freeze`: 10.33 % differs, the
review's failure), job thread uncaught and open budget not passed (`cumadh --smoke-project`), far
plane fixed (`cumadh --smoke-nav`: distance 1899, far 1732), F4's re-display (survives:
equivalent, above).

**Verified**: Windows MSVC debug and release, warnings as errors: **582/582 each** (553 non-GPU with
`-j 8`, then 29 GPU serially; the baseline's failing `cumadh_smoke_freeze` now passes, plus
`cumadh_smoke_freeze_scale2`, `cumadh_paint_pool_equals_budget` and 23 new headless tests). Linux
(Docker `cre-m4-fix-linux`, volume `cre-m2review-cache`, ubuntu 24.04, gcc 13 -Werror, Qt
6.11.2, xvfb + lavapipe): `ctest -LE bench` **575/575** (skipped by design: the C-locale JSON
case, Blender), `cumadh_smoke_freeze_scale2` and `cumadh_smoke_gpu_paint` included. clang 18 + libc++
18 `-fsyntax-only -Wall -Wextra -Wshadow -Werror` of 130 core, sculpt, paint, io and bake
sources: 0 failures. Strawberry gcc -Wshadow of every changed headless source: clean.
clang-format 23 clean on every changed file; every source under 800 lines. `.ts` refreshed
(1194 source texts, 12 new). (After this run the orchestrator moved to a leaner testing
policy; these checks had already been done.)

**Left for the user**: confirm the normal-map threshold (F7); Ptex stays deferred (M4
should, "Defer to after M4"); a Mac run of the GPU paint smoke with fast math off (F8).

### M4 GPU paint slice: texture painting on the GPU (ADR-023; 2026-10-02)

User decision for TD-011: "GPU painting + recommend NVIDIA". Painting runs on the GPU by
default (compute passes over 64 x 64 texel tiles, composite, display blocks and mips; the CPU
document authoritative between strokes, tiles read back while a stroke goes on and at pen-up);
the CPU path stays as reference, as fallback (budget full, a lost readback: the stroke is
replayed on the CPU, with a message) and as `cumadh --paint-cpu`. README's system requirements
now say "NVIDIA RTX-class GPU highly recommended (other Vulkan 1.3 GPUs supported, including
Apple Silicon via MoltenVK)"; the PRD is unchanged.

**PRD M4 must "8 k paint stroke latency <= 32 ms": PASS (ADR-023 (e)).** `cumadh --bench-paint
1000000 --bench-strokes 10 --bench-spacing <s> [--paint-cpu]` (release, RTX 3080 Laptop at 165
Hz, viewport 1707 x 883, 1 M faces, one 8192 x 8192 Diffuse tile, Paint Brush 50 px, 200 Hz pen
moving 10 px a sample; machine idle, runs in the order CPU, GPU, CPU, GPU per spacing; every run
undo bit-exact, 0 validation errors):

| Spacing | Path, run | Sample to frame submitted p50 / p95 / max | Worker CPU per batch | GPU per dab (jobs p50 / p95) | Pen-up |
|---|---|---|---|---|---|
| 0.1 | CPU 1 | 527 / 2162 / 2749 ms | 383 ms | - | 297 ms |
| 0.1 | GPU 1 | **11.0 / 20.8 / 90.6 ms** | 5.1 ms | 1.08 ms (1.7 / 3.7) | 58 ms |
| 0.1 | CPU 2 | 1049 / 2800 / 3285 ms | 552 ms | - | 340 ms |
| 0.1 | GPU 2 | **10.9 / 21.6 / 36.0 ms** | 5.2 ms | 1.08 ms (1.7 / 3.7) | 60 ms |
| 0.25 | CPU 1 | 148 / 305 / 412 ms | 80 ms | - | 57 ms |
| 0.25 | GPU 1 | **10.3 / 21.8 / 33.2 ms** | 3.8 ms | 1.96 ms (1.7 / 3.7) | 54 ms |
| 0.25 | CPU 2 | 258 / 420 / 510 ms | 119 ms | - | 70 ms |
| 0.25 | GPU 2 | **9.7 / 18.2 / 37.1 ms** | 3.6 ms | 1.89 ms (1.7 / 2.3) | 56 ms |

GPU "per dab" is the paint jobs' GPU time (timestamps) over their dabs, composite and display
included (fewer dabs per job at 0.25). The worker's batch is the CPU front half (faces gathered
per dab on the pool, triangles binned, the pass packed: `cumadh_paint_bench --gpu-front 1`: 3.3 ms
p50 per two-sample batch at 1920 x 1080). Optimisations measured on the way: gather and packing
on the pool (5.6 -> 3.3 ms a batch), tiles read back while the stroke goes on (pen-up wait 40
-> 18 ms of 77 MB), pen-up copies on the pool (apply 40-50 -> ~10 ms); p95 30.1 -> 20-22 ms.

- **Equivalence with the CPU** (`cumadh --smoke-gpu-paint`, 64 cases: six brushes, a stamp and
  a stencil in five formats; eleven blend modes in 8-bit sRGB and float; Paint and Airbrush on
  64 islands shuffled in UV 1 texel apart; two fallbacks through the app's PaintStrokeJob):
  bit-identical to the CPU reference on the RTX 3080 (largest difference 0 in every layer and
  composite sample), two GPU runs identical, undo/redo bit-exact against the GPU's readback
  (composites remade on the GPU too), display texture = the composite's blocks and mips byte
  for byte. lavapipe: within the pre-registered tolerance (the gpu-labelled test passes in the
  Linux job). First measurement (before correctly rounded division and root in the shaders):
  27 of 62 cases failed, float stamp/stencil/projection beyond the tolerance in 0.05-0.08 % of
  texels; the arithmetic was fixed, not the rule (LESSON-PERF-014).
- **Memory budget**: per channel one tile pool and one mask pool, each up to min(device
  `maxStorageBufferRange`, 2 GiB, half the largest device-local heap), all pools within that
  half (here 2048 MB a pool, 4008 MB in all); LRU eviction of tiles not in use; a stroke that
  does not fit is painted on the CPU with "This stroke needed more GPU memory than the paint
  budget; it was painted on the CPU." (tested by the smoke's budget case).
- **Tests**: headless `[paint][gpu]` (9: tile cache, pass layout, a GPU stroke's readbacks
  against the CPU stroke through a stand-in GPU, abandon, budget, lost readback);
  `cumadh --smoke-gpu-paint` (gpu); `cumadh --smoke-paint` now checks the channel paints on the path
  the app chose with no fallback, and runs twice (`cumadh_smoke_paint` GPU, `cumadh_smoke_paint_cpu`):
  Save -> Open bit-exact on both paths.
- **Mutants: 20, 19 killed** (release, executable deleted before each build; rig and log in the
  session scratchpad `mutants/`): gutter ignoring the UV coverage, padding too narrow, no gutter,
  paintOver ignoring alpha, no stroke mask, falloff index, Multiply as Screen, display not sRGB,
  division unrefined, stamp fade ignored, stencil never tiled, Clone reading fresh paint, no
  stroke-start copy, a repainted tile not read again, readbacks applied newest first, flush
  keeping a stale cache, the channel not put on the GPU (`cumadh --smoke-paint`), eviction of
  pinned tiles and an empty work clearing freshness (headless). **Survived**: a tile touched but
  never painted keeping the GPU's composite (LESSON-ARCH-009): with correctly rounded division
  `(a x c) / a` gives `c` back on this GPU, so the mutant is equivalent here; before that fix it
  failed float undo in 22 cases (before the dropped-tile rule and the
  division fix). Two seam mutants first survived the original plane (no island
  close enough): the islands fixture was added and kills them.
- **Verified**: Windows MSVC debug and release, warnings as errors: 557 of 558 each (531
  non-GPU with -j 8, 26 of 27 GPU serially; +11 since 547: 9 headless, `cumadh_smoke_paint_cpu`,
  `cumadh_smoke_gpu_paint`); the failure, `cumadh_smoke_freeze` step 'show-overlay' (10.33 % of the
  frame), fails the same way on the baseline 087ee60 built from a worktree: not this slice
  (open below). Linux (Docker `cre-m4-gpupaint-linux`, volume `cre-m2review-cache`, ubuntu 24.04,
  gcc 13 -Werror, Qt 6.11.2, xvfb + lavapipe): `ctest -LE bench` 551/551 (skipped by design: the
  C-locale JSON case, Blender), `cumadh_smoke_gpu_paint` and both paint smokes included. clang 18 +
  libc++ 18 `-fsyntax-only -Wall -Wextra -Wshadow -Werror` of 148 core, sculpt, paint, io, bake,
  gpu and render sources: 0 failures. gcc 13 (Strawberry) -Wshadow of every new source: clean
  after one fix (a reference to a temporary, LESSON-BUG-007). clang-format 23 clean; every
  source under 800 lines; scans pass. Vulkan validation layer on in every debug GPU test: 0
  errors.
- **Open**: `cumadh_smoke_freeze` 'show-overlay' fails on this machine at the baseline too (passes
  on Linux): needs a look outside this slice. MoltenVK not run here (no Mac): see ADR-023 and
  the report's concerns (fast math, storage buffer limits). Opacity and Incandescence paint on
  the CPU (no material shows them).

### M4 export slice: `.cumadh` v1, OBJ/FBX export, Extract Texture Maps (ADR-020, ADR-021; merged 2026-10-02)

- **`.cumadh` v1** (ADR-020, `src/io/project`; minizip-ng linked by `cumadh_io` alone and
  included by `zip_archive.cpp` alone, both checked): a zip of a versioned manifest,
  versioned little-endian blobs (base mesh, 64-vertex offset blocks for base detail and
  sculpt layers, freeze masks), material and light rig JSON, camera and bookmarks, and each
  paint layer as PNG/EXR per UDIM tile (`io::encodeImage`/`decodeImage`, in memory).
  Levels are rebuilt by subdivision on load with their offsets put back; newer versions and
  damaged, truncated or foreign files are refused; written via a temp file and rename.
- **Export** (ADR-021): OBJ + MTL and Cumadh's own binary FBX 7.4 writer: the shown or a
  chosen level, UVs, a material per object with its textures copied beside the file, paint
  channels as their composite (and each layer when asked) per UDIM tile, sculpt layers
  flattened or one mesh file per layer.
- **App**: File > New Project (Ctrl+N), Open Project (Ctrl+O), Open Recent, Save Project
  (Ctrl+S), Save Project As, Export (Ctrl+E), all remappable; the unsaved-changes prompt
  (also before Import and on closing); Mesh > Extract Texture Maps with every
  MUDBOX_PARITY §6 option, baking on a worker with progress and cancel.
- **PRD M4 "Paint layers survive `.cumadh` save/load bit-exactly": PASS.** Headless: `a
  project round-trips every level, layer, mask, material and paint layer bit for bit`
  (`[io][project]`; 8-bit, 16-bit and float channels, two UDIM tiles). In the app:
  `cumadh_smoke_paint` steps 9-12 (strokes painted through Qt's input path, Save, New, Open:
  every layer's properties and texels and every composite tile bit-identical, the frame
  pixel-identical to the one before saving, GPU blocks equal to the composite).
- **FBX re-import in Blender**: `cumadh_fbx_export_imports_in_blender` (label `blender`)
  passes with Blender 5.1.2 in Windows debug and release (counts, positions and UVs within
  1e-6, the material, each texture on its Principled BSDF input); skipped on Linux (no
  Blender), as CI.
- **Mutants: 14** in the export worktree (`[project]`, `[export]`): 13 killed (opacity not
  saved, inherited freeze kept, newer version accepted, CRC error ignored, -0.0 blocks
  dropped, corner range unchecked, finals not recomputed, duplicate layer ids accepted,
  paint tiles past 1001 dropped, FBX UV index all zero, MTL map_Bump missing, layer opacity
  ignored per layer, FBX last corner not negated). The 14th, "paint composite not
  exported", did not compile there (C4100) and proved nothing; at the merge it was re-run
  in a compiling form and is killed by `[export]` (2 of 6 cases fail) and by `cumadh
  --smoke-paint` (step 13).

### m4 merge of the export slice (2026-10-02)

- **Conflicts** (six files, all "both added"): `docs/ARCHITECTURE.md` (ADR-018's paint
  amendment, then ADR-020 and ADR-021 from export, then ADR-022 from paint; numbering
  kept), `src/app/CMakeLists.txt` (both smokes; `cumadh_paint` linked), `src/app/main.cpp`
  (`--smoke-paint`, `--bench-paint` and `--smoke-project` side by side),
  `src/app/main_window.h` (both sets of accessors and members), `tests/CMakeLists.txt` (the
  UDIM home scan and the zip include scan with the Blender check), `tests/app/CMakeLists.txt`
  (both smokes). Bake's tiles are `UdimCoordinates` now: Extract Texture Maps uses
  `number()`, `kFirstUdim` and `validUdim` (`core/image/udim.h`); the UDIM home scan passes.
- **One paint owner** (ADR-020 "Paint source"): `ProjectController` and `ExportController`
  read `PaintController::sceneDocuments()` (the live documents, kept alive until the worker
  ends); Open hands each loaded document to `PaintController::adoptDocument` and is
  reported failed, without taking the file's path, if one cannot be adopted; New, Open and
  Import clear paint by replacing the scene. The temporary `project()->paint(i)` holder and
  `setPaintSource` are gone. Save, Open, New and Export are refused while a paint stroke is
  held (B2).
- **Tests**: `cumadh --smoke-paint` steps 8-14 (smoke_paint.h): refusals during a held paint
  stroke, Save, New (no paint left), a fresh plane without paint, Open (bit-identical
  paint, pixel-identical frame, GPU = composite), OBJ export (`map_Kd` is the composite,
  read back bit for bit) and FBX export (names it).
- **Mutants: 16, all killed** by `cumadh --smoke-paint` (debug; `cumadh.exe` deleted before each
  build; rig and log in the session scratchpad `m4merge2/`): save ignores the live document;
  open does not adopt; adopts onto the wrong object; export ignores the live document; the
  project or the exporter not given the paint owner (2); `sceneDocuments` hands out no
  documents (first form did not compile, re-run); adopt sends no composites to the GPU;
  adopt makes no GPU textures; New keeps the old paint; the scene-change refusal ignores
  strokes; Export, Save, Open and New each ignoring the refusal (4); the export material not
  naming the composite.
- **Verified**: Windows MSVC debug and release, warnings as errors: **547/547 each** (522
  non-GPU with `-j 8`, then 25 GPU serially; m4's 530 plus the export branch's 17). Linux
  (Docker ubuntu 24.04, gcc 13, `-Wall -Wextra -Wpedantic -Wshadow -Werror`, Qt 6.11.2,
  lavapipe): `ctest -LE bench` **540/540** (skipped: the C-locale JSON test, Blender).
  clang 18 + libc++ 18 `-fsyntax-only -Wall -Wextra -Wshadow -Werror` of the 125 core,
  sculpt, paint, io and bake sources: 0 failures. clang-format 23.1.2 (`tools/check_format.py`):
  580 files clean. Every source under 800 lines. Scans pass: UDIM home, headless includes,
  headless imports, the Qt import control, the zip include. `.ts` files refreshed (1182
  source texts, 182 new).
- **Found, not fixed**: setting up a paint channel is not an undo step, so it alone does
  not mark the project modified (closing then does not ask); painting does.

### M4 paint slice: texture painting in the app (ADR-019 amended, ADR-022; 2026-10-02)

- **Paint mode** (Paint menu, P, remappable; MUDBOX_PARITY §1 Paint Tools tray, §9):
  a press paints the target object's current channel and layer instead of sculpting, on
  the one stroke worker (ADR-011 amended: `sculpt::WorkerStroke`), with the same sampler,
  falloff, stamp and stencil (§4, §5); paint mode turns Lit Shading on, and Lit Shading
  (L, the View menu or paint mode) opens the Material and Lights panels. **Paint Tools
  panel**: Paint Mode, Paint Brush, Airbrush, Dry Brush, Clone, Projection (the active
  stencil's image), Paint Erase; Size, Strength (opacity, the Airbrush's flow), colour
  picker with sRGB hex, the last eight colours as swatches, the channel and its state, Set
  Up Channel, Dry Brush depth, Clone UV offset. **Paint Layers panel** (§7, per channel):
  the layers top first with visibility check boxes and their opacity, blend mode and lock
  in words; Visible, Locked, opacity 0-100, blend mode (§7's eleven); New, Duplicate,
  Delete, Merge Down, Move Up/Down, Rename, all undoable commands
  (`paint/paint_layer_commands.h`, run on the level worker like the sculpt layer
  commands). **Set Up Channel**: size 1 k-8 k (4 k default), the channel's ADR-019 format
  or another it can hold, the UDIM tiles of the object's UVs, the memory a full layer
  takes; one layer to start (not an undo step).
- **Display**: each channel feeds the material channel of its name (Diffuse, Specular,
  Gloss, Bump, Normal, Reflection, Emissive) in place of a file texture; Opacity and
  Incandescence are painted but not shown (no material channel yet). Dirty 64 x 64 tiles
  reach the GPU as block patches with their mip texels (ADR-022), equal to a full upload
  byte for byte. The shader shows a texture over its channel's constant by its alpha.
  Material texture files now load on a thread pool.
- **Freeze and Mirror** are not applied to paint: §3 lists Mirror among the sculpt tools'
  properties and §7 the freeze mask among sculpt features; neither says paint follows them
  (documented in ADR-019; for the side-by-side check).
- **Unifications** (orchestrator decisions): vertex normals are angle weighted everywhere
  (core `computeVertexNormals`, the vertex patch, the bake: a display normal equals the
  bake's, tested); the viewport's tangents are the bake's MikkTSpace
  (`bake::MikkTangentGenerator`, registered in `main`, equal to `computeMikkTangents`
  corner for corner, tested; the built-in generator is gone); the UDIM numbering lives in
  `core/image/udim.h` only (a ctest scans `src`). Brush goldens moved by at most 0.02
  levels on average (Flatten), no pixel over 24; the PBR golden by 0.01; brush behaviour
  untouched (vertex counts identical).
- **One paint owner** for the `.cumadh` / export branch: `PaintController::document(object)`
  and `adoptDocument(object, document)`.

**TD-009 resolved** (TECHNICAL_DEBT.md): the "phase outside the timers" was an accounting
error: a batch of several strokes timed each from the batch's start (`cumadh --bench-stroke
40000000`: 14.0 ms "per dab" against 5.0 ms of timed phases, 49 s of worker time in 18 s of
wall time). Fixed and tested; after the fix, two runs: 4.94 / 5.22 ms per dab = samples 4.84
/ 5.11 + stroke end 0.10 + lock wait 0.0001. Not paging: resident 5.8 -> 6.1 GB, 275 k soft
faults in 18 s, 3.9-4.1 GB free. The real 40 M lag is throughput (1.47 dabs per sample x 5
ms per dab > 5 ms), costed as TD-010 (non-critical).

**PRD M4 must "8 k paint stroke latency <= 32 ms": not met at the brief's load; user
decision asked (TD-011).** `cumadh --bench-paint 1000000 --bench-strokes 10` (release, RTX 3080
Laptop at 165 Hz, viewport 1707 x 883 maximised without panels, 1 M-face plane with four UV
islands filling the viewport's height, one 8192 x 8192 Diffuse tile, Paint Brush 50 px, 200
Hz pen, 10 strokes of 120 samples; machine idle, configurations interleaved A B A B; undo of
every stroke left the layer and the composite empty, 0 validation errors):

| Configuration | Batches | Texels a dab reaches | Worker per painting dab (find / paint) | Flush to GPU per batch | Sample to frame submitted p50 / p95 / max |
|---|---|---|---|---|---|
| A: pen 10 px a sample (2000 px/s), spacing 0.1 (default), run 1 | 24 | ~330 k | 1.0 / 1.5 ms (whole-stroke batches) | 32 ms | **519 / 1950 / 2524 ms** |
| A, run 2 | 21 | | 1.0 / 1.5 ms | 35 ms | **738 / 2335 / 2530 ms** |
| B: pen 5 px a sample (1000 px/s), spacing 0.25, run 1 | 342 | 306 k | 2.8 / 5.0 ms | 7.5 ms | **42 / 66 / 94 ms** |
| B, run 2 | 328 | 302 k | 2.8 / 5.1 ms | 7.9 ms | **43 / 63 / 105 ms** |

Before tuning (same harness): pen 5 px at spacing 0.1: p50 60, p95 84 ms; pen 10 px at 0.25:
113 / 269 ms. The render thread's recording of a batch's copies is 3 ms p95 in B. A is
backlog: about 2 dabs per pen sample at ~8 ms a dab of CPU work cannot keep up with 5 ms
samples, so batches grow to whole strokes. In B the worker runs ~19 ms batches of ~3.6
samples: latency = waiting for the batch (~10 ms) + the batch (~19 ms) + the frame.
Optimisations made: (1) capped strokes resolved per worker batch (one texel pass with the
largest weight of the batch's dabs; per-face dab lists; `cumadh_paint_bench --batch`: per pen
sample 10.0 ms at batch 1, 7.0 at 2, 5.5 at 4, against 14 ms before at 1080 px); (2) the undo
record built per batch (pen-up 13 ms in B, was 16-24 ms + the whole stroke's copies); (3)
only dirty 64 x 64 blocks uploaded, with their mip texels, recorded into the frame, never a
whole texture; (4) mip sRGB encoding through thresholds instead of pow. The remaining cost
is CPU texel work: about 15 ns a texel a dab and 2.8 ms a dab to gather faces and build
triangles at 8 k. Options for the user: accept p95 ~65 ms at 1000 px/s with spacing 0.25
(and change the default spacing), define the must at a smaller brush or slower pen, or
fund GPU painting (3-5 d, ADR-002's deferred GPU compute).

**PBR slice evidence** (m4-pbr, merged before this slice; from its report and ADR-018, not
re-run here): `cumadh --bench-render --bench-generate 20000000` release, RTX 3080 Laptop, 640 x
746 viewport, 4x MSAA, interleaved runs:

| 20 M triangles, off screen | fps | GPU p50 |
|---|---|---|
| Matcap | 247-257 | 3.6 ms |
| Lit | 249-253 | 3.7 ms |
| Lit, UVs (37 k seam extras), four 2048 x 2048 textures over two UDIM tiles | 201-204 | 4.6 ms |

Its ctest counts as reported: 439 and 434 (the split between builds is in that report).

Real-app check (release, scratch profile, no other cumadh.exe, SendInput with the window in
front; screenshots in the scratchpad's `paint-ui`, inspected): a UV sphere imported; P
turned paint mode and lit shading on and opened the Material and Lights panels (Paint
Tools in front); Paint > Set Up Channel (keyboard: Alt+F, Right x 4, S, Enter) made a 4096
x 4096 Diffuse channel; a mouse stroke painted an orange band on the sphere and put its
colour in the swatches; Ctrl+Z took it off ("Undid Paint Brush Stroke"), Ctrl+Y put it
back. Seen: the Set Up Channel button sits below the Paint Tools panel's fold at that
window size (it scrolls; the menu command reaches it); the lower hemisphere shows the grid
through it in lit shading (as before this slice).

Evidence (local, 2026-10-02):
- Windows debug and release, MSVC warnings as errors: **530/530 ctest** each (506 non-GPU + 24 GPU; the baseline was 517 = 495 + 22: +2 GPU `cumadh_smoke_paint`, `cumadh_bench_paint_small`; +11 non-GPU: TD-009 timing, UDIM numbering and agreement, the UDIM home scan, angle-weighted normals, MikkTSpace equality, partial upload equals full, the sRGB encoder, two paint layer command tests, the per-batch undo record, batching inside islands; the old area-weighting and built-in tangent tests were replaced).
- Linux (Docker `cre-m4-paintui-linux` on volume `cre-m2review-cache`, ubuntu 24.04, gcc
  13.3 `-Werror`, Qt 6.11.2, xvfb + lavapipe): **523/523 `ctest -LE bench`** (the C-locale
  JSON case skipped by design), including `cumadh_smoke_paint` on lavapipe. Its first run found
  a gcc `-Wshadow` error in the batch path, fixed.
- clang 18.1.3 + libc++ 18 (`-fsyntax-only -Wall -Wextra -Wshadow -Werror`, Docker
  `cre-m4-paintui-clang`): all **127** `src/core`, `src/sculpt`, `src/io`, `src/bake`,
  `src/paint` and `src/render` sources clean (render without its generated SPIR-V file).
- gcc 13.2 (Strawberry) `-Wpedantic -Wshadow -Werror` syntax check of every changed core,
  sculpt, bake, paint, render, io, test and app source clean (after the two fixes: a shadow
  and a brace initialiser missing the new `live` member); clang-format 23.1.1 clean on all
  545 sources (`tools/check_format.py` now runs in batches); every source under 800 lines;
  the include scan and the new UDIM home scan pass.
- Mutants: **19, all killed** (release, executable and .ilk deleted before each build; rig
  `D:\tmp\cre-m4paint\mutate.py`, logs in `D:\tmp\cre-m4paint\mutants\`): TD-009 timing from
  the batch start; UDIM last row unbounded, row length 9; normals with equal corner weights;
  the vertex patch area weighted (3 bit-identity tests); MikkTSpace sign dropped; a pyramid
  parent from the wrong child; a block level's offset; the sRGB threshold search off by one;
  an undo-record tile not marked for a new copy; a batch taking its first dab's weight;
  Delete's undo on top; Merge's undo leaving the lower layer merged; the properties command
  forgetting the blend (survived first: the test now checks what redo set); Duplicate's redo
  with a new id; the UDIM numbering defined elsewhere (scan ctest); and three on the GPU path
  through `cumadh --smoke-paint`: the shader ignoring coverage, paint flush not sending, the
  undo job skipping the paint flush.

### M4 bake slice: map extraction (ADR-016, ADR-017; merged 2026-10-02)

- **`src/bake` (`cumadh_bake`)**, Qt-, Vulkan- and codec-free (in both isolation checks and
  the include scan): normal (tangent, object), displacement, vector displacement
  (Absolute Tangent, Relative Tangent, Object, World), AO and cavity, per UDIM tile,
  against the smoothed target in MikkTSpace frames (vcpkg `mikktspace`, zlib); source
  found by the subdivision correspondence or by ray casting (Closest / Furthest outside
  / Furthest inside); supersampling, conservative coverage, edge padding, progress,
  cancellation; bit-identical for any thread count (a deterministic `WorkerPool`).
- **One image type.** A baked tile is a `BakedTile` (`bake/baked_tile.h`): a core
  `cumadh::Image` (32-bit float, linear) plus its UDIM tile and per-texel coverage; the
  bake's own float buffer is gone. Files are io's: `cumadh_vdm_assets` writes each tile with
  `io::writeImage` as a float EXR named by `io::udimTilePath` (`vdm.<UDIM>.exr` ->
  `vdm.1001.exr`); the PFM files and Blender's PFM-to-EXR conversion step are gone.
  Blender reads the VDM as a tiled (UDIM) image, Arnold through `vdm.<udim>.exr`.
- **ADR numbers**: the bake slice's ADR-015/016 are ADR-016 (map extraction) and ADR-017
  (VDM spaces), after slice 1's ADR-015 (image I/O). The ADR index gained ADR-014.

PRD M4 musts, `python tools/vdm_validate.py --build build/windows-msvc-release`
(2026-10-02, after the merge; asset: 54-quad UV sphere, level 4, 1024 x 1024):

| Must | Result | Evidence |
|---|---|---|
| 1. VDM from a known asset reproduces the high-res surface in Blender (Cycles) and Maya (Arnold), absolute tangent, within 0.5 % of the bbox diagonal | **pass** | Blender 5.1.2 Cycles (Vector Displacement node, Tangent, midlevel 0, scale 1; Subdivision Surface 4 levels, Keep Corners): max **0.0159 %**, RMS 0.0022 % (705 964 rendered points from 14 views; undisplaced control 2.83 %). Arnold 7.4.3.2 (`kick` from MtoA for Maya 2026; catclark 4, pin_corners, vector_map tangent XZY): max **0.0306 %**, RMS 0.0111 % (1 263 848 points; control 2.84 %). In-house applier 0.0103 %. Same as before the merge (0.016 %, 0.031 %) |
| 2. Normal map matches a reference bake within LSB tolerance after MikkTSpace alignment | **pass** (interior) | Against Blender 5.1.2's Cycles selected-to-active bake, same cage: **99.983 %** of interior texels (844 560) within 1 LSB, max 4 LSB at three island corners; all texels including island rims 99.33 % within 1 LSB (max 34). Same as before the merge |

**Open defaults** (Cumadh's choice, for the user to confirm or to check against Mudbox): cavity reach 2 % and AO distance 25 % of the source's
bounding-box diagonal; displacement written raw (midpoint 0, scale 1: object units,
what renderers read with midlevel 0; Normalise is an option). **Relative Tangent is
Cumadh-defined** (Mudbox keeps its relative frame private): R along dP/du, G along the
normal scaled by sqrt(|dP/du x dP/dv|), B along dP/dv, in UV units, for stamps and
layers, not renderers (ADR-017).

**TD-009** (40 M worker time per dab 2-5x its phases): resolved in the M4 paint slice
(an accounting error; above).

Evidence (local, 2026-10-02, merge of `m4-bake` into `m4`):
- Windows debug and release, MSVC warnings as errors: **434/434 ctest** each (403 on
  `m4` + 413 on `m4-bake` - 383 shared + 1 new: `A baked tile is a linear float image
  with its coverage`). `mikktspace` installed by the manifest (`VCPKG_ROOT=D:\vcpkg`;
  the build folders had `VCPKG_MANIFEST_INSTALL=OFF` cached, so the configure was re-run
  with it on).
- Linux (Docker `cre-m4-merge-linux` on volume `cre-m2review-cache`, ubuntu 24.04, gcc
  13.3 `-Werror`, Qt 6.11.2, xvfb + lavapipe): **430/430 `ctest -LE bench`**.
- clang 18.1.3 + libc++ 18 (`-fsyntax-only -Wall -Wextra -Wshadow -Werror`, Docker
  `cre-m4-merge-clang`): all **93** `src/core`, `src/sculpt`, `src/io` and `src/bake`
  sources clean.
- gcc 13.2 `-Wpedantic -Wshadow -Werror` syntax check of every `src/bake` and `tests/bake`
  source (17) clean; clang-format 23.1.1 clean; every source under 800 lines; the
  isolation checks (`cumadh_bake` and `cumadh_vdm_assets` Qt/Vulkan-free, `cumadh_bake` codec-free
  at configure) and the include scan pass.

### M4 slice 1: image I/O, TD-006, the M3 test gap (2026-10-02)

- **Image files** (ADR-015): OpenImageIO 3.1.14 from vcpkg, no port features
  (`tiff` pinned to ZIP + JPEG, `minizip-ng` to zlib; licences in RESEARCH §5, none GPL
  or LGPL), linked privately by `cumadh_io` alone. `io/image/image_io.h` reads and writes
  EXR (float or half; ZIP or PIZ), TIFF (8/16-bit, float; ZIP), PNG (8/16-bit), JPEG
  (8-bit); samples unconverted (alpha left unassociated); a linear/sRGB tag (TIFF has
  no linear tag: a linear integer TIFF reads back as sRGB, documented). `cumadh::Image`
  (`core/image/image.h`) carries images to and from bake and paint. UDIM
  (`io/image/udim.h`): tile 1001 + u + 10 v, `<UDIM>` patterns, discovery by listing.
- **Isolation**: `cumadh_core` and `cumadh_sculpt` fail the configure step if their link
  graph reaches an image codec; the ctest `cumadh_headless_sources_include_no_qt_vulkan_or_codecs`
  scans `src/core`, `src/sculpt`, `src/bake`, `src/paint` for Qt, Vulkan or codec includes.
- **Stamps and stencils** are decoded by io/image (`app/alpha_shelf.cpp`); QImage no
  longer reads image files. 8-bit files keep their exact bytes (stamp goldens unchanged);
  16-bit and float files go through floats. `cumadh --smoke-stamps` now adds a 16-bit TIFF
  stamp and a float EXR stencil and checks both hold strokes back: closes M3's open
  §5 item (TIFF needed an undeployed Qt plugin, EXR was not read).
- **TD-006 resolved** (ADR-009 amended): on dense levels a base face is cut into cells
  of at most 1024 faces (the descendants of one level-1 quad at level 6); ownership,
  slots and leaves are per cell. Owner base faces (partial re-smoothing) and the face
  order of every sum are unchanged: every golden passed untouched; patches stay
  bit-identical to a full upload (tests).
- **M3 test gap**: `A layer command makes the levels above stale and marks the vertices'
  BVH leaves dirty` kills the reviewer's survivor `refreshFinals_not_written`.
- `--bench-stroke` reports moved vertices per editing dab and patched vertices per batch.

TD-006, per dab on level 6 (release, RTX 3080 Laptop, 32 GB with 8.7-11.3 GB
available; not an idle machine: 14-24 % CPU from other work). A scratch driver (not
committed, `D:\tmp\cre-m4s1\dab_bench.cpp`) on the `--bench-stroke` torus: 200 dabs of
radius 2 % of the bounding sphere's diameter along the ring, each `setPositions` plus
`takeDirtyLeaves` (edit), then `makeVertexPatch` (patch); ms p50 / p95, interleaved pairs:

| 99 x 99 torus, level 6 (40.1 M faces) | Leaves | Moved / patched vertices (p50) | Edit | Patch | Edit + patch |
|---|---|---|---|---|---|
| before, run 1 | 9 801 | 55 666 / 200 640 | 7.16 / 8.83 | 15.9 / 22.2 | **23.2 / 30.4** |
| before, run 2 | | | 7.56 / 9.88 | 17.2 / 23.9 | **25.0 / 34.1** |
| before, run 3 | | | 6.85 / 8.61 | 15.7 / 20.8 | **22.7 / 29.0** |
| before, run 4 | | | | | **21.6 / 27.3** |
| after, run 1 | 39 204 | 55 666 / 119 726 | 5.22 / 6.41 | 3.50 / 4.73 | **8.67 / 11.1** |
| after, runs 4 and 5 | | | | | **8.00 / 10.7**, **8.27 / 10.4** |
| after, runs 2 and 3 (disturbed) | | | 7.15 / 64.2, 5.62 / 35.8 | 58.7 / 152, 4.05 / 42.4 | 78.7 / 199, 9.69 / 74.3 |

A 50 x 50 torus at level 6 (10.2 M faces, dab radius scaled so it covers as many level
faces): patched 212 928 -> 123 951, edit + patch p50 25.3-27.5 -> 8.1-10.5 ms (p95
36.0-38.1 -> 10.7-11.3 in the undisturbed runs). Level 5 is a control: base faces there
have 1 024 faces, so nothing is cut; `--bench-stroke 5000000` (3 pairs) patched the same
~23 k vertices per batch and latency p95 15.4-23.1 before against 20.1-23.8 after, noise
of the shared machine.

`cumadh --bench-stroke 40000000` (3 interleaved pairs; 200 Hz pen, 20 strokes): at 40 M the
worker falls seconds behind the pen in both builds, so the end-to-end latency is
backlog, not dab cost (p95 12.8-25.7 s before, 6.0-13.6 s after). Per editing dab: find
3.2-5.2 -> 2.7-3.9 ms, write 4.1-5.6 -> 2.5-3.4 ms; worker time per dab 31-55 -> 15-31 ms;
patched vertices per batch 1.49-1.82 M -> 0.81-1.15 M; undo restored the level bit for
bit and no validation error in every run. The worker's time per dab is two to five
times its timed phases (find + brush + write, 5-11 ms), in both builds: something in the
stroke path at 40 M outside the measured phases (or paging: the app holds about 8 GB
here) costs more than the patches did. **Open**, not chased in this slice: TD-009.

Evidence (local, 2026-10-02):
- Windows debug and release, MSVC warnings as errors: **403/403 ctest** each (383 before:
  +4 image type, +10 image files, +3 UDIM, +1 BVH cells, +1 layer command, +1 include
  scan). Debug was run `-j 4`: `cumadh_smoke_nav` lost
  focus to a parallel GUI test once and passed alone; release ran the GPU tests serially.
- Linux (Docker `cre-m4-s1-linux` on volume `cre-m2review-cache`, ubuntu 24.04, gcc 13.3
  `-Werror`, Qt 6.11.2, xvfb + lavapipe; OpenImageIO built into the volume's vcpkg cache
  by `cre-m4-s1-vcpkg`, 15 min): **399/399 `ctest -LE bench`** (the C-locale JSON case
  skipped by design).
- clang 18.1.3 + libc++ 18 (`-std=c++20 -stdlib=libc++ -fsyntax-only -Wall -Wextra
  -Wshadow -Werror`, Docker `cre-m4-s1-clang`, OpenImageIO's Linux headers): all 85
  `src/core`, `src/sculpt` and `src/io` sources clean.
- gcc `-Wshadow -Werror` syntax check of every changed core, sculpt, io and test source
  (Strawberry gcc); clang-format 23.1.1 clean; every file under 800 lines.
- Mutants: 14, all killed (release, executable deleted before each build; rig
  `D:\tmp\cre-m4s1\mutate.py`, logs in `D:\tmp\cre-m4s1\mutants\`). UDIM: tile offset 1000,
  discovery accepting 1000, tiles sorted descending. Image files: float EXR written as
  half (4 tests fail), 16-bit files read as float (3), associated alpha on read (3) and on
  write (2), the colour tag ignored, a failed pixel read accepted (truncated files).
  TD-006: neighbours dropped between cells of one base face (both vertex-patch
  bit-identity tests, the neighbour invariant test and the cell test fail), no cells at
  all (the cell test), first-come ownership (the thread-count determinism test). M3 gap:
  `refreshFinals_not_written` (the new layer test: level 3 still current, no dirty
  leaves). Isolation: `#include <OpenImageIO/imageio.h>` in `core/image/image.cpp` (the
  include-scan ctest).

**M3 (sculpt layers, masking, stamps and stencils): on branch `m3`, stacked on
`m2` → `m1` (none merged to main).** **Started with M2's user checks still pending (user:
"start m3", 2026-09-30):** M2 criterion 2's reading of the 16 ms, the brush defaults and
the real-head symmetry check, and M1's hands-on hardware checks (below), are open.

### M3 review fixes (2026-10-02)

The independent M3 review found the branch not mergeable (two blockers, eleven
follow-ups). What changed:

- **B1 keyboard focus in hidden tabs** (`app/dock_panels.h`): Qt moves a panel that is
  behind another tab off screen but keeps it "visible", so Tab went through about twenty
  hidden controls. A panel's content is now disabled while it is off screen. View >
  <panel> shows the panel, brings its tab to the front and focuses its first control
  (same command ids, so saved hotkeys still apply); View > Close Panel closes the focused
  one. `cumadh --smoke-nav` triggers every panel command and walks a full Tab round from each
  panel: every stop must be shown, have a visible region and be the topmost widget there
  (54-64 stops per round).
- **B2 stamped-stroke latency** (`core/math/worker_pool.h`, `sculpt/dab_alpha.h`): the
  stamp and stencil factors of a dab of 2048 vertices or more are shared over a pool the
  stroke worker keeps (threads sleep between dabs); zero weights skip the lookup and a
  stencil of opacity 0 is not read. Bits unchanged: no golden moved. Measured below; the
  target is met in some rounds, not reliably: **user decision**.
- **F1 check boxes** (`app/check_indicator.h`): `CheckIndicatorStyle`, a proxy over the
  platform style, draws every check box indicator with the item delegate's code: a
  1.5-pixel text-coloured outline (84 pixels at 3:1 or more against the #f3f3f3 window;
  the Windows 11 style's own box reached 1) and a black or white tick on the selection
  fill (#0067c0, 5.11:1 on the window; 18 tick pixels). `cumadh --smoke-nav` measures a plain
  QCheckBox.
- **F2 stencil from the keyboard**: Position X/Y, Angle and Scale spin boxes in the
  Stencils panel, in step with the S+drags both ways. `cumadh --smoke-stamps` checks they show
  the dragged placement and that Up in each moves, turns and scales the stencil.
- **F3 whole-level layer toggle**: listing a layer's vertices, flagging their BVH leaves
  and allocating the patch now run in parallel; `cumadh --bench-layers --bench-band <percent>`
  measures any coverage. Still over 100 ms at full coverage: **user decision** (below).
- **F4 commands during a job**: every layer command and Freeze's whole-level commands
  refuse before reading the stack when a job or stroke runs (`refuseWhileBusy`, now
  public); the Layers panel disables its commands and controls on `busyChanged`;
  `toggleVisible`/`toggleLocked` null-check the layer. `cumadh --smoke-concurrency` fires all
  14 during a layer job: each only says Cumadh is busy, the stack is unchanged, every panel
  command is disabled.
- **F5 docs**: this block; ADR-014's stale "stamps and stencils do not modulate it yet"
  replaced; ADR-011 gains the pool; TD-001/004/005/006 re-owned (TECHNICAL_DEBT.md).
- **F6 tests for surviving mutants**: `A stamped Freeze stroke with World symmetry freezes
  the mirror image of its primary`, `Symmetric Grab and Smear latch their weights with the
  stamp and the stencil`.
- **F7 zero-weight vertices** (`sculpt/frozen_filter.h` `WriteFilter`): a vertex whose
  final weight is exactly 0 (fully frozen, or masked by the stamp or stencil) is neither
  written nor recorded. A 40-pixel press half under a stencil on the level-3 sphere
  records 100 vertices (2 936 bytes) instead of 210 (6 016 bytes); undo and redo stay
  bit-exact (`A vertex the stencil masks out is neither written nor recorded, and undo
  stays bit-exact`).
- **F8 topological symmetry and the stencil**: decided for the own pixel, as World and
  Local copies do: the primary's brush runs a second time on its weights before the
  stencil, and each partner moves by that displacement times the stencil at its own
  pixel. Code and comment (`symmetric_dabs.h` `DabContext::alpha`) agree; `A topological
  partner takes the stencil at its own pixel, as a World copy does` (Sculpt and Grab: 0
  vertices move under black, 68 under white on the mirror side, within 1e-5 of World).
- **F9 dead code**: five LayersDock accessors, `DabAlpha::stampOn`,
  `VulkanViewport::stencilOverlay` and `StencilController::setLockToCamera` removed.
  "Lock to camera": the stored flag and its JSON field are removed, not implemented: §5
  names the option without saying what it does, and any behaviour would be invented.
  Presets that still carry `"lockToCamera"` load (tested). **User decision**: what Lock
  to camera should do.
- **F10 file sizes**: `level_controller.cpp` 721 -> 419 lines (`level_history.cpp` 335:
  command names, layer command plumbing, history); `render_thread.cpp` 756 -> 674
  (`render_thread_readback.cpp` 102). Largest file now `smoke_stamps.cpp`, 732 lines.
- **F11 macOS**: the BVH build's owner minimum uses `std::atomic` storage instead of
  `std::atomic_ref`, which libc++ before 19 lacks.
- Also: `.ts` refreshed (26 new strings, Irish untranslated); `level_controller.cpp`'s
  non-ASCII strings had been double-encoded by a PowerShell edit during the split and
  were repaired (LESSON-BUILD-015; Linux `cumadh_smoke_multires` caught it).

Evidence (local, 2026-10-02, HEAD after the fixes):
- Windows debug and release, MSVC warnings as errors: **383/383 ctest** each (375 before:
  +3 worker pool, +4 alpha symmetry, +1 large-layer listing).
- Linux (Docker `cre-m3-fix-linux2` on volume `cre-m2review-cache`, ubuntu 24.04, gcc 13.3
  `-Werror`, Qt 6.11.2, xvfb + lavapipe): **379/379 `ctest -LE bench`** (the C-locale JSON
  case skipped by design).
- clang 18.1.3 + libc++ 18 (`-std=c++20 -stdlib=libc++ -fsyntax-only -Wall -Wextra
  -Wshadow -Werror`, Docker `cre-m3-fix-clang`): all 76 `src/core` and `src/sculpt`
  sources clean; the same check on the old `level_bvh.cpp` fails ("no member named
  'atomic_ref' in namespace 'std'").
- gcc `-Wshadow -Werror` syntax check of the 36 changed `.cpp` files (Strawberry gcc);
  clang-format 23 clean; every file under 800 lines.
- Mutants (11, release, executable deleted before each build; rig and results: session
  scratchpad `m3fix/mutate.py`, `m3fix/mutants/`), all killed: panels not tracked (Tab
  reached the hidden Camera panel's controls), View commands toggling as before (panels
  left off screen), the check box style not installed (outline 1 pixel, tick 0); zero
  weights kept and, separately, frozen vertices kept by the write filter; the Freeze
  mirror stamp not mirrored and the symmetric latch ignoring the alpha (the reviewer's two
  survivors); a topological partner taking its source's stencil; moveUp reading the stack
  during a job ("Layer 1 is already the top layer" instead of the busy message) and the
  panel's commands left enabled; the pool dropping an index.
- Not done: real-app SendInput (other agents' apps were running on the shared desktop,
  LESSON-TEST-017); the reviewer's `refreshFinals_not_written` survivor was not in this
  list and is still open.

Stamped strokes (B2; `cumadh --bench-stroke 5000000`, release, RTX 3080 Laptop, 165 Hz,
200 Hz synthetic pen, Scales stamp following the stroke, Noise stencil tiled; worker ms
per editing dab and end-to-end latency p95 in ms; the five rounds whose plain run was not
disturbed by other load, each round all configurations back to back):

| Round | M2 plain | plain | stamp | stamp + stencil | before fix: stamp | before fix: stamp + stencil |
|---|---|---|---|---|---|---|
| 0 | 1.81 / 30.3 | 1.51 / 18.8 | 2.25 (+49 %) / 46.3 | 3.64 (+142 %) / 479.8 | 2.99 / 101.8 | 3.30 / 162.2 |
| 2 | 1.64 / 19.5 | 1.68 / 21.8 | 1.96 (+17 %) / 23.6 | 1.94 (+15 %) / 20.7 | 2.11 / 27.6 | 2.25 / 30.1 |
| 3 | 1.40 / 17.1 | 1.38 / 15.4 | 1.85 (+34 %) / 24.7 | 1.90 (+38 %) / 23.9 | 1.91 / 19.8 | 2.24 / 28.2 |
| 6 | | 1.33 / 12.9 | 1.75 (+32 %) / 21.8 | 2.23 (+68 %) / 37.8 | | |
| 7 | | 1.75 / 29.6 | 2.12 (+21 %) / 29.5 | 2.40 (+37 %) / 54.9 | | |

M2 and M3 plain are equal. Against the build before the fix, a stamped dab's worker
cost fell 3-7 % (find 0.84 and 0.80 ms against 1.03 and 0.92) and a stamp + stencil dab's
14-15 %, with its p95 down from 30.1 to 20.7 and 28.2 to 23.9 ms; the stamp-only p95 was
lower in round 2 (23.6 against 27.6) and higher in round 3 (24.7 against 19.8). Stamped
dabs still cost 17-49 % more than plain (median 32 %), stamp + stencil 15-68 % (median
38 %), against a target of about 20 %; the p95 is close to plain only in round 2. Pools
of 4 threads and of 1 were tried against 16 (three rounds): no better. About a third of
the remaining cost is in the write phase (+0.1-0.2 ms a dab, also with one thread), not
in the factors. **User decision**: accept this, or plan a deeper change (an 8-bit image
read through a 256-entry table, which keeps the bits, and one matrix multiply for the
stencil's projection, which changes its rounding and the stencil golden).

Whole-level layer toggle (F3): `cumadh --bench-layers 5000000 [--bench-band
100]`, release, 165 Hz, 40 toggles a run, toggle request to submission of the frame showing
it (and to the command back on the history), p50 / p95 / max ms, rounds back to back:

| Round | 15 % layers (753 k vertices), before fix | 15 %, after | 100 % layers (5.01 M vertices), after |
|---|---|---|---|
| 0 | 89.6 / 129.0 / 154.7 | 60.3 / 74.3 / 77.2 | 249.1 / 291.2 / 409.3 (job p95 266.4) |
| 1 | 63.6 / 72.8 / 84.4 | 76.4 / 84.3 / 97.5 | 265.4 / 305.4 / 354.9 (job p95 280.7) |
| 2 | 74.4 / 83.8 / 85.0 | 53.5 / 60.9 / 68.7 | 275.2 / 312.8 / 325.8 (job p95 288.0) |

Every run restored the level bit-exactly. The reviewer measured 359 ms p95 at full
coverage; now 291-313 ms. Where a full toggle's time goes (one probe run under load, before
the change -> after): listing the layer's vertices 36-42 -> a few ms, finding their leaves
26-30 -> a few ms, recomputing the finals 45-53 ms (unchanged), refitting the leaf boxes
about 35 ms, allocating the patch 37-50 ms (now three arrays side by side), filling it
(positions and normals of 5 M vertices) 74-93 ms, then the upload. The finals cannot be
updated incrementally (subtract or add the toggled layer's share) and stay bit-exact: the
canonical final sums the visible layers bottom first, and floating-point addition does not
reassociate, so undo and re-smoothing would no longer reproduce the same bits; at full
coverage the step is bound by reading every layer's offsets (about 900 MB). Uploading the
whole buffer instead of 4 900 regions was not tried: the upload is the smallest part.
**User decision**: criterion 1 passes as the PRD states it (10 layers, the 15 % bands);
whole-level layers miss 100 ms by about a factor of three.

### M3 slice 3: freeze (ADR-014, 2026-10-01)

- **Core** (`core/mesh/freeze_mask.h`, `core/undo/freeze_commands.h`): the mask is
  `Mesh::freeze` per level (dense float, empty until used), set through
  `MultiresMesh::setFreeze` (marks the BVH leaves dirty); a new level inherits the level
  below's mask with OpenSubdiv's linear (varying) weights; values within 1e-3 of 0 or 1
  snap. Invert, Clear, Freeze by Curvature (relative umbrella mean curvature x the
  model's radius; a sphere reads 1) and Freeze Border (the level's open border; a closed
  mesh has none) as undo commands; Freeze strokes as `FreezeDelta`s.
- **Sculpt**: every brush weight x (1 − freeze), fully frozen vertices left out of the
  write and the undo record (`sculpt/frozen_filter.h`), in the engine and in both
  symmetric copies; a topological partner moves by its own mask. The Freeze brush is the
  18th `BrushKind`, run by `sculpt::FreezeStroke`: paint, Ctrl erase, Shift smooth the
  mask, Ctrl+Shift invert (§3), mirrored with symmetry; Strength 100 by default.
- **Render**: a third vertex stream carries the mask (full uploads and patches); the
  matcap shader tints frozen surface blue and darkens diagonal stripes (not colour only),
  scaled by an overlay opacity.
- **App**: Mesh > Freeze (Invert Freeze, Clear Freeze, Freeze by Curvature…, Freeze
  Border, Show Freeze, Freeze Overlay Opacity…; all in the hotkey table without default
  keys: §8 lists none), Freeze in the Sculpt menu and Sculpt Tools panel (no mnemonic:
  every letter of "Freeze" is taken in that menu), Edit > Undo names each command. `.ts`
  refreshed (33 new strings, Irish untranslated).

Evidence (local, 2026-10-01):
- Windows debug, MSVC warnings as errors: **363/363 ctest** (347 before: +15 headless
  cases, `cumadh_smoke_freeze`). Release: **363/363 ctest**.
- Linux (Docker `cre-m3-freeze-linux` on volume `cre-m2review-cache`, ubuntu 24.04, gcc
  13.3 `-Werror`, Qt 6.11.2, xvfb + lavapipe): **359/359 `ctest -LE bench`** at commit
  a2d7bec (before the test-only commit 5251883), `cumadh_smoke_freeze` included.
- gcc `-Wshadow -Werror` syntax check of every changed C++ file; clang-format 23 clean;
  every file under 800 lines (largest `level_controller.cpp`, 721); `cumadh_core` /
  `cumadh_sculpt` Qt- and Vulkan-free (`cumadh_headless_imports_no_qt_or_vulkan`).
- PRD M3 must: `Frozen vertices move exactly 0.0 under every brush with and without
  symmetry and layers`: 18 brushes x {off, World X, Topological} x {base detail, layer}
  = 108 runs on a half-frozen relief sphere (level 2): every frozen vertex's position,
  base detail and layer offset bit-identical and absent from the undo record, while the
  same stroke without the mask moves frozen-half vertices and the masked stroke still
  moves free ones.
- Mutants (24, debug, executable and `.ilk` deleted before each build; rig and results:
  session scratchpad `freeze/mutate.py`, `freeze/mutants-run1.json`, `-run2.json`), all
  killed: weights ignoring the mask in the engine, its latch and the symmetric copies;
  frozen vertices written by the engine or the symmetric dabs; topological partner not
  scaled or scaled twice; Freeze paint rule, World mirror and snap; delta undo, recorder
  re-recording; no propagation, Catmull-Clark propagation; no dirty leaves, patch without
  the mask; border, curvature union and scale; Invert command; the worker routing Freeze
  to the engine; GPU patch without the mask, overlay without stripes, Show Freeze ignored
  (the last three by `cumadh --smoke-freeze`). Two first survived (the write filter, engine
  and symmetric) because a zero weight already kept every bit; the must test now also
  checks the undo record (LESSON-TEST-024). One first failed to build (an unused
  variable) and was rewritten.
- Screenshots (`cumadh --smoke-freeze --smoke-output`, session scratchpad `freeze/`, looked
  at): `freeze_01_all-frozen.png` the whole sphere blue with diagonal stripes;
  `freeze_08_curvature.png` the rim of a bump frozen and striped, the rest plain.
- Real app (release, fresh scratch profile, real keyboard and mouse input, no other
  `cumadh.exe`; frames in the session scratchpad `freeze/real/`, looked at): quad_sphere.obj,
  Shift+D x2, Alt+M F I (Invert Freeze: the sphere blue and striped, "Inverted the freeze
  of quad_sphere at level 2"), a Sculpt drag across it: nothing moved; Alt+M F C (Clear),
  the same drag raised a ridge; Ctrl+Z x3 back to the plain sphere ("Undid Invert
  Freeze"); Alt+F4 exit 0. The Freeze brush itself was not painted with real input (its
  button sits below the Sculpt Tools panel's fold at the default window size and it has no
  default key); headless tests and the worker cover it.

Open (M3 slice 3): whether Mudbox carries a mask between existing levels when stepping
(Cumadh: per level, inherited only when a level is added); Mudbox's default Freeze
strength; "freeze border of level" read as the mesh's open border; Ctrl+F freeze from
selection (§7 should; no selection yet). (The Freeze brush ignoring stamps and stencils,
TD-008, is resolved in M3 slice 2.)

### M3 slice 1: sculpt layers (ADR-013, 2026-10-01)

- **Core** (`core/multires/sculpt_layers.h`, `core/undo/layer_commands.h`): a layer stack
  per level above the base (name, opacity -1..1, visible, locked, offsets in the level's
  tangent frames in 64-vertex blocks); the level's ADR-008 `detail` is its base detail.
  final = smoothed + frame * (detail + Σ visible opacity * offset), bottom first, zero
  offsets skipped. Add, delete, duplicate, merge down (into the layer below or the base
  detail), move up/down, opacity, show/hide, lock, rename: undo commands that recompute
  only the vertices their layers touch. Strokes write the current layer (the change
  divided by the opacity: the brush lands where it aims); locked, hidden, under-1 %
  layers refuse; level 0 has no layers. Deleting a level takes its layers with it
  (undoable).
- **App**: the Layers panel (`app/layers_dock.h`, View > Layers Panel): the shown level's
  layers top first plus a "Base (no layer)" row, a visibility check box per row (Space),
  "(60 %, locked)" in words, the current layer's Visible / Locked / Opacity (slider and
  spin box, -100..100 %), New / Duplicate / Move Up / Move Down / Merge Down / Delete /
  Rename… and a line saying where strokes go; Mesh > Sculpt Layers has the same commands,
  all in the hotkey table (§8 Delete deletes the current layer while the panel has focus;
  no other defaults, §8 lists none). Edit > Undo names each command ("Undo Hide Layer").
  Layer commands run on the level worker (ADR-011): refused during a stroke, and strokes,
  level commands, undo and Import are refused while one runs. `.ts` refreshed (91 new
  strings, Irish untranslated like the rest).
- **TD-006 not done** in this slice (left for the next M3 slice, TECHNICAL_DEBT.md).

M3 acceptance (PRD §6):

| # | Criterion | Status |
|---|---|---|
| 1 | 10 layers at level 5 on a 5 M mesh: toggling visibility < 100 ms | **pass** (release, RTX 3080 Laptop, 165 Hz, `cumadh --bench-layers 5000000`): toggle request to submission of the frame showing it, 40 toggles of layers of ~750 k vertices each on a 5 017 600-face level: p50 66.4 / p95 87.2 / max 91.1 ms and p50 64.9 / p95 69.2 / max 71.6 ms (two runs); after every layer is shown again the level is bit-identical to before. The first version took p50 241 / p95 1036 ms (ADR-013 "Performance"). Layers: 99 MB (dense would be 602 MB). Re-measured after the review fixes (2026-10-02): p95 60.9-84.3 ms; whole-level layers (`--bench-band 100`) p95 291-313 ms, over budget (**user decision**, M3 review fixes above) |
| 2 | Editing level 1 with a layer at level 5 preserves the layer's detail (visual + numeric) | **pass**: numeric, `Editing level 1 with a layer at level 5 preserves the layer's detail (numeric)` (partial and full re-smoothing: every layer offset bit-identical, every level-5 final exactly the new smoothed surface plus the same layered offsets); in the app, `cumadh --smoke-layers` checks the same and saves frames (`layers_15_level5-after-level1-edit.png`: the level-1 bulge on the right with the level-5 ripples running across it unchanged; looked at) |
| 3 | Frozen vertices move 0.0 under any brush | **pass**: `Frozen vertices move exactly 0.0 under every brush with and without symmetry and layers` (18 brushes x 3 symmetry modes x base/layer, positions, base detail and layer offsets bit-identical, frozen vertices absent from the undo record; Windows debug and release, Linux); real app: a Sculpt drag over an inverted (fully frozen) sphere moved nothing (M3 slice 3) |
| 4 | Stamp/stencil behaviours (§5) | **pass except one item** (branch `m3-integrate`): 14 of §5's 15 items automated (checklist below); "Lock to camera" is not implemented and no longer stored (§5 does not say what it does: **user decision**, M3 review fixes); the Mudbox feel of the drags, overlay and default stamps needs the user's check |
| deliverable | create, delete, duplicate, merge, opacity, mute, lock, per-level stacks, offsets per D7 | **in**; §7's Merge Visible, Flatten, solo, drag reordering and per-level tabs are not (open) |

Evidence (local, 2026-10-01):
- Windows debug and release, MSVC warnings as errors: **308/308 ctest** each (291 before:
  +13 headless test cases, `cumadh_smoke_layers`, `cumadh_bench_layers_small`, and the
  concurrency smoke's new layer part).
- Linux (Docker `cre-m3-layers-linux` on volume `cre-m2review-cache`, ubuntu 24.04, gcc
  13.3 `-Werror`, Qt 6.11.2, xvfb + lavapipe): **304/304 `ctest -LE bench`** (the C-locale
  JSON case skipped by design), `cumadh_smoke_layers` and the concurrency smoke included.
- gcc `-Wshadow -Werror` syntax check of every changed file; clang-format 23 clean; every
  file under 800 lines (largest `level_controller.cpp`, 708); `cumadh_core` / `cumadh_sculpt`
  Qt- and Vulkan-free (`cumadh_headless_imports_no_qt_or_vulkan`).
- Mutants (14, debug, executables and `.ilk` deleted before each build), all killed: a
  layer write not divided by the opacity; hidden layers still summed; hiding recomputing
  no vertex; merge ignoring the lower opacity; strokes of different layers merged by the
  history; full and (separately) partial re-smoothing without the layers; a locked layer
  taking writes; undoing a delete putting the layer on top; undoing a duplicate keeping
  the used id; a parallel patch group summing the next group's vertices; a stroke into a
  layer writing the base detail; a layer command ignoring a stroke in flight
  (`cumadh_smoke_concurrency`); a layer command sending no GPU patch (`cumadh_smoke_layers`).
  Three first survived and made the tests stronger: the preservation test now uses a
  base where the level-1 edit re-smooths in part (and checks it did), the 50-operation
  undo test compares every intermediate state, and the duplicate/delete test checks the
  restored order. Rig and results: session scratchpad `layers/mutate.py`,
  `layers/mutants*.json`.
- Real app (release, fresh scratch profile, real input, no other `cumadh.exe`; frames in the
  session scratchpad `layers/real/`): quad_sphere.obj, Shift+D x3, Mesh > Sculpt Layers >
  New Layer three times with a stroke on each (Ctrl on the second), Show or Hide (the
  third ridge goes and comes back), Merge Down ("Merged sculpt layer “Layer 3” into
  Layer 2"), Lock then a stroke: refused ("The stroke was not applied: sculpt layer
  “Layer 2” is locked."), Ctrl+Z x24 back to the plain base at level 0, Alt+F4 exit 0.
  The opacity spin box was not reached by the script (the panel showed one row; opacity is
  covered by the smoke and the core tests).

Open (M3 slice 1): the right dock column now holds five panels and the Layers panel gets
about one list row at the default window size (layout decision); MUDBOX_PARITY §7's Merge
Visible, Flatten, solo, drag reordering and per-level tabs; layers on level 0; whether
Mudbox scales strokes on a faded layer (Cumadh lands them where aimed); TD-006.

### M3 slice 2: stamps, stencils, brush presets in the stroke engine and the UI (2026-10-01)

- **Engine** (`sculpt/dab_alpha.h`): w = falloff x strength x stamp(uv) x stencil(pixel)
  x (1 - freeze). The stamp is placed per dab after the region scan (average normal,
  stroke direction); the stencil is looked up at each vertex's pixel through the stroke's
  camera snapshot (`PixelProjection`, `core/scene/navigation.h`, the inverse of
  `rayThroughPixel`). One `StampRandom` per stroke, seeded from the first dab like Spray.
  Latching brushes keep the stamp of the latch; a symmetric dab's mirror copy takes the
  primary's stamp carried across the mirror (the mirror image, same random draws). A
  stamp's own spacing replaces the brush's in the sampler (`effectiveSpacing`). No
  allocation per vertex. Fixtures may hold a stencil; images are resolved by name
  (`resolveFixtureAlphas`): headless from `tests/data/alphas/*.pgm` (written and checked by
  `tools/gen_stamps.py`), the app from the PNGs with Qt.
- **Defaults**: Spray "Round Soft" (random rotation), Repeat "Crater" (follow stroke),
  Imprint "Scales"; Repeat and Imprint take the plateau falloff so the stamp shapes the
  impression. Goldens regenerated: `brush_spray/repeat/imprint.json` and `.png` changed
  (positions and images; the stroke inputs are kept), new `brush_sculpt_stamp.json`
  (Scales, follow stroke, every randomize option, fade) and `brush_sculpt_stencil.json`
  (tiled Noise stencil, turned 30°, scale 0.6). The other 15 brush goldens are unchanged.
- **App**: Stamps, Stencils and Brush Presets panels (left column, one tab group);
  Objects, Camera and Layers are one tab group on the right with Layers in front.
  Sculpt > Stencil: Show Stencil (Q), Transform Stencil (S held + left/middle/right drag:
  move/turn/scale), Fit Stencil to View, all in the hotkey table. The stencil overlay is
  drawn by the render thread (`render/stencil_overlay.h`). User folders
  `<config>/stamps`, `<config>/stencils`; user presets `<config>/brushes`. `.ts` refreshed
  (108 new strings).
- **TD-008 resolved**: Freeze strokes (`FreezeStroke`) take the same stamp and stencil
  factors (`A stencil and a stamp shape a Freeze stroke`).
- **Sculpt Tools**: the 18 brush buttons sit above the scrolling settings in rows of five,
  so all stay in view (smoke-checked at 1366 x 768 and 1920 x 1080).
- **UI fix**: a selected row's visibility check box (Objects, Layers) is drawn by the item
  delegate on Base with a tick; the Windows 11 style's tick did not show there (an
  accent box on the accent selection: "empty box"). `cumadh --smoke-stamps` measures the tick.

MUDBOX_PARITY §5 checklist:

| §5 item | Status | Evidence |
|---|---|---|
| Stamp library panel of image alphas | pass (PNG, TIFF, EXR; M4 slice 1) | `cumadh --smoke-stamps` libraries: every default image listed with a thumbnail; a 16-bit TIFF user stamp and a float EXR user stencil are listed and hold strokes back (decoded by io/image, ADR-015). A file that cannot be decoded is skipped with a warning |
| Stamp user folders | pass | smoke: an image added to `<config>/stamps` is listed and used by a stroke |
| Rotate fixed / follow stroke / random | pass | `stamp_test.cpp` (core); golden `brush_sculpt_stamp.json` (follow stroke); determinism test (random) |
| Scale | pass | `stamp_test.cpp`; `A stamp multiplies each vertex's weight by the alpha under it` (scale 1.5) |
| Spacing | pass | `A stamp's own spacing replaces the brush's while the stamp is in use` |
| Randomize rotation / scale / strength | pass | `Stamped strokes are deterministic and their jitter is seeded by the stroke's start`; golden stamped stroke |
| Invert | pass | `A stamp multiplies ...` (invert swaps the halves) |
| Fade | pass | `stamp_test.cpp`; golden stamped stroke (fade 0.25) |
| Sampled in tangent space aligned to stroke direction | pass | `stamp_test.cpp`; golden stamped stroke; mirrored stamp test |
| Stencil library panel, one active at a time | pass | smoke: libraries and arrow-key choice |
| Show/hide Q | pass | smoke: Q hides the overlay (frame equal to no stencil) and a hidden stencil does not act |
| Move S+LMB, rotate S+MMB, scale S+RMB | pass | smoke: drag amounts exact, no sculpting, camera unchanged, release disarms; `stencil_test.cpp` |
| Opacity, Invert, Tile | pass | `stencil_test.cpp`; engine test (opacity 0 = off); smoke (tiled black stencil holds a stroke back) |
| Lock to camera | **open (user decision)** | not implemented; the unused stored flag was removed (M3 review F9): §5 names it without its behaviour. The stencil stays put on screen as the camera moves |
| Stencil modulates any tool at the projected point | pass (sculpt) | `A stencil modulates every brush ...` (Sculpt, Bulge, Grab; perspective and orthographic); `A stencil and a stamp shape a Freeze stroke`; golden stencilled stroke; paint tools are M4 |
| Feel (drag rates, overlay look, default stamps) | needs the user's check | |

**M2 (multires + sculpt engine core): code complete on branch `m2`, stacked on `m1`; user checks pending.**
**Started before M1 closed (user exception, 2026-09-29):** M1's remaining items are
hands-on hardware checks only (tablet pens, the §2 feel check, a Mac; below).

### M2 review fixes (2026-09-30)

The independent M2 review found M2 not mergeable: two reproduced memory-safety bugs in
the thread ownership ADR-011 promised. Both are fixed, with every follow-up. Each test
below failed (or the process crashed) on a mutant restoring the old behaviour, built
after deleting the executables and every `.ilk` (LESSON-BUILD-009); the rig and its
results are in the session scratchpad (`fix/mutate.py`, `fix/mutants.json`).

| Item | Fix | Test (fails on the mutant) |
|---|---|---|
| B1 quit during or just after a stroke (use-after-free or hang) | workers share ownership of the scene (aliasing `shared_ptr`) and the mesh lock; the undo job too; `MainWindow::stopBackgroundWork` (close, destructor, `main()` after `exec()`) ends, waits for and joins the stroke worker and level job before any child dies (ADR-011 "Lifetime") | `cumadh_smoke_quit_mid_stroke_1`..`_5` (the event loop ends right after a release, the worker held behind the lock; no stroke may be in flight when the viewport goes; each run exits 0 in about 2 s, timeout 60 s) - mutant "window does not stop the workers": FAIL "a stroke was still in flight when the viewport was destroyed"; `The worker keeps the mesh and its lock alive while it uses them` - mutant "non-owning mesh pointer" |
| B2 Import during undo/redo or a level job | Import refused with a status message and disabled while a stroke, level command, undo or redo is in flight (`sceneChangeRefused`); undo/redo lend their command (`UndoStack::beginUndo`/`finishStep`), and a lent stack refuses every change, clear included (ADR-010 "Threads") | `cumadh_smoke_concurrency` (undo held behind the lock, then Import: refused, history intact, undo bit-exact, Import works once idle) - mutant "no busy check"; `A lent command blocks every change of the stack until it is settled` - mutant "clear while lent" |
| F1 one-writer tests | new headless and app tests | `The worker writes the mesh only while it holds the mesh lock` - mutant "never takes the lock" (survived the review); `A stroke is in progress until its finished callback has returned` - mutant "counter dropped before the callback" (survived the review); `cumadh_smoke_concurrency` part 1 (undo, Add Level, Import during a held stroke) - mutant "level commands ignore a stroke" |
| F2 straddle "nearer copy wins" | test on level 3 with a stroke 2 px from the plane, checking first that vertices on the far side are reached | `Where both copies reach a vertex off the plane, the nearer copy moves it` - mutant "always the primary" (survived the review) |
| F3 Grab/Smear under Topological and Tangent | tests | `Grab and Smear with Topological symmetry pull a posed head's partners as far` - mutant "live instead of latched positions" (survived the review); `... with Tangent symmetry leave the sphere mirrored` |
| F4 Alt mnemonics into scrolling panels | `keepFocusInView` on the Sculpt Tools and Falloff scroll areas scrolls the whole focused control into view (ensureWidgetVisible showed only a spin box's caret, LESSON-UI-010) | `cumadh --smoke-nav` UI checks: every labelled panel control reached by its Alt mnemonic from the panel's far end, in view and under no other dock; 6 of 6 needed a scroll |
| F5 memory guard and the history | the history's bytes count against the new-level budget (`fitsBudget(..., heldElsewhere)`); the refusal says what the history holds; chosen over trimming or offering to drop history (ADR-010) | `The memory guard counts the level a deleted level's history entry holds` - mutant "ignores the history"; `cumadh --smoke-multires` step `budget-counts-history` |
| F6 curve editor announcements | QAccessibleValueInterface (the selected point) and QAccessibleValueChangeEvent on every edit and selection; the description stays | `cumadh --smoke-nav` curve editor check: an arrow key raises ValueChanged and DescriptionChanged for the editor; the value is the selected point |
| F7 Preset follows the curve | the matching preset, or Custom | curve editor check: Custom after an edit, the preset's own index after setting it |
| F8 dead code | removed `pickArmed`, `choiceBox`, `statusLabel`, `brushCursorShown`, `isDirty`, `leafOfRank`, `baseFaceCount`, `facesScanned`, `CommandGroup`/`beginGroup`/`endGroup`, `VulkanViewport::meshLock()`; `undoBudgetForRam` now sets the history's cap (an eighth of RAM); `setListener` drives the Edit menu | build |
| F9 bench_dab | retired; its per-phase cost (find, brush, write per editing dab) is in `--bench-stroke`'s `worker.msPerEditingDab`; `--smoke-dirty-upload` records its dab on the history; stale comments fixed | `cumadh_bench_stroke_small`, `cumadh_smoke_dirty_upload` |
| F10 steady stroke, smoothing, spacing UI | Sculpt Tools: Dab spacing (% of radius), Steady stroke + String length, Stroke smoothing, per brush, `tr()`, .ts refreshed | `cumadh --smoke-nav` UI checks: controls are Tab stops, set the brush, follow the brush |
| F11 docs | this section, the symmetry section and the M2 table below; TD-006 re-owned to M3 | - |
| F12 plausible races | `LevelMirrors` keeps the base map apart (read by the panel while the worker extends levels); a starting render thread uploads under the mesh lock | `The topological mirror propagates to subdivision level 2` (addresses stable) - mutant "levels in a vector"; `cumadh_smoke_concurrency` part 3 (no frame while the lock is held) - mutant "no lock at start-up" |

Evidence (RTX 3080 Laptop, local, 2026-09-30):
- Windows debug and release, MSVC warnings as errors: **291/291 ctest** each (281 before:
  +8 headless test cases, -3 removed with the unused group API, +6 smoke entries
  (concurrency, quit x5), -1 `cumadh_bench_dab_small`).
- Linux (Docker volume `cre-m2review-cache`, ubuntu 24.04, gcc 13.3, `-Werror`, xvfb +
  lavapipe, Qt 6.11.2 via aqt): **288/288 ctest -LE bench** (one test case skipped by
  design: the C-locale JSON case), including the concurrency and five quit smokes.
- Mutants (12, each built after deleting the executable and every `.ilk`): all killed,
  the review's four survivors included (never taking the lock, finishing before the
  callback, always-primary straddle, live instead of latched positions).
- clang-format clean; every source file under 800 lines; `cumadh_core` / `cumadh_sculpt` stay
  Qt- and Vulkan-free (`cumadh_headless_imports_no_qt_or_vulkan`).
- Real app (release, fresh scratch profile per run, real input, no other `cumadh.exe`):
  quad_sphere.obj, Shift+D to level 4 (393 k faces), a drag across the viewport and
  Alt+F4 at once, five times: exit 0 each, 268-312 ms after Alt+F4. Alt+Y, Alt+Z, Alt+G,
  Alt+Y at the default window size: the focused Mirror list, Size and Strength sliders
  are on screen (UI Automation `IsOffscreen` false; the Mirror list scrolled into view
  with its focus frame, screenshot in the scratchpad `fix/realapp/`).
- CI: not run (GitHub billing, LESSON-TEST-016); the Linux run above stands in for it.

### Symmetry (ADR-012, M2)

- World X/Y/Z, Local X/Y/Z (the object's base-bounds centre), Tangent and Topological
  (MUDBOX_PARITY §3 Mirror, §8 X/Y/Z toggles), in the Sculpt menu's Mirror Mode submenu
  and the Sculpt Tools panel, with Find / Pick Centre Edge and a status line.
- Tests: `tests/core/mesh/topological_mirror_test.cpp` (a procedural head proxy,
  mirrored in X only, shuffled numbering, an off-centre UV seam and a one-sided UV
  island, and a posed variant: every vertex paired from a picked and from an
  auto-detected edge; propagation to level 2; a lopsided mesh fails with a reason),
  `tests/sculpt/symmetry_test.cpp` (every brush under World X mirrored within 1e-5; the
  straddle rule off and on the plane; Local; Topological and Tangent on the sphere;
  Topological on the posed head; Grab and Smear under Topological and Tangent; one undo
  entry for both sides), `symmetry_golden_test.cpp` (`brush_sculpt_mirror_x.json`).
- PRD M2 should, "Topological symmetry works on a mirrored-but-asymmetric-UV head
  mesh": **passes on a generated head proxy; no real head mesh tested** (user: try a
  real scan or a sculpted head).

### M2 slice 6: the other 14 brushes, the falloff curve editor, the brush cursor (2026-09-30)

- **Brushes** (`sculpt/ops/`, one file each, MUDBOX_PARITY §3): all 17 of PRD M2, in
  §3's order in the Sculpt menu and the Sculpt Tools panel (a 4-column grid). Engine
  hooks (additive): the dab's area-weighted average position and plane, per-vertex
  normals on request, the stroke direction in world space; a brush can lock the first
  dab's plane (Flatten), press once (Imprint) or scatter each dab into 3 smaller ones
  from a per-stroke splitmix64 seed (Spray); latching brushes get the latched set's
  normal (Smear). Ctrl inverts every brush but Grab and Smear; Shift smooths with any.

  | Brush | Behaviour (Cumadh's reading of §3) | Defaults (Size, Strength; other) |
  |---|---|---|
  | Pinch | toward the stroke's centre line in the dab's plane, min(1, 0.5 w) per dab | 15, 25 |
  | Flatten | toward the first dab's plane (locked), both sides, min(1, w) | 15, 25 |
  | Foamy | along each vertex normal at 0.1 r w, relaxed toward the neighbours by min(1, 0.25 w) | 15, 25; soft falloff |
  | Spray | 3 dabs per dab at random in its disc (radius 0.25-0.5, strength 0.5-1), each 0.6 r w along the average normal | 30, 25; spacing 0.5 |
  | Repeat | separate impressions of the falloff, 0.3 r w, two radii apart | 15, 25; spacing 2 |
  | Imprint | one impression per stroke, 0.5 r w | 40, 25 |
  | Wax | rises toward a cap 0.1 r above the dab's plane at 0.1 r w, slowing to 0 at the cap | 15, 25 |
  | Scrape | points above the dab's plane move down to it, min(1, w) | 15, 25 |
  | Fill | points below the dab's plane move up to it, min(1, w) | 15, 25 |
  | Knife | sinks 0.4 r w and closes in on the centre line by min(1, 0.5 w) | 8, 25; sharp falloff |
  | Smear | latches; slides the latched set by the cursor offset less its normal part | 30, 100 |
  | Bulge | along each vertex normal at 0.1 r w | 15, 25 |
  | Amplify | away from the neighbours' mean by w (the umbrella detail) | 15, 25 |
  | Contrast | heights from the dab's plane scaled by 1 + 0.5 w | 15, 25 |

  §3 gives numbers for Sculpt only: every default above is to be compared with
  Mudbox 2025 (open question). Out of scope (need M3 or later): stamps (Use Stamp,
  Randomize, Imprint's drag-to-size, Repeat's and Spray's alphas), stencils, freeze,
  Direction (Normal/Screen/X/Y/Z), Build Up, Remember Size, Flatten's per-dab option,
  Grab along normal, Ctrl+Shift.
- **Golden tests**: `tests/golden/brush_<id>.json` and `.png` for the 14; relief brushes
  run on the Sculpt ridge (`"after"`), Fill fills the Knife groove (LESSON-TEST-015),
  Smear drags across the ridge, Imprint is one click. `cumadh --golden-brushes` shows each
  fixture after its baseline and hides the panels first (LESSON-UI-009). References
  looked at: Pinch sharpens the ridge; Flatten raises a planar shelf along it; Foamy a
  soft rounded ridge; Spray a scatter of bumps; Repeat a row of beads; Imprint one round
  bump; Wax a ridge with a level top; Scrape shaves the ridge; Knife a thin crease;
  Fill half fills it; Smear kinks the ridge sideways; Bulge a ridge; Amplify and
  Contrast a sharper ridge. Sculpt, Smooth and Grab unchanged bit for bit.
- **Falloff curve editor** (`app/curve_editor.h`, ARCHITECTURE §5, §4): up to 8
  points, drag, add on click, right-click or Delete, a footprint disc. Keyboard: Tab /
  Shift+Tab walk the points and leave past either end, Home / End, arrows nudge 0.01
  (Shift 0.1), Insert or + adds, Delete / Backspace / - removes; focus frame, selected
  point as a larger ring and its values as text; a QAccessible Chart whose description
  is the summary. The **Falloff panel** (`app/falloff_dock.h`, View > Falloff Panel)
  edits the current brush's falloff or its Strength / Size on Pressure curve, with the
  12 presets, Reset and the two pressure toggles; curves live per brush for the
  session (saving is M3). Sculpt Tools and Falloff scroll, so they do not hold the
  window taller.
- **Brush cursor** (`render::BrushCursor`): a light-on-dark screen-space ring of the
  brush Size, drawn by the render thread; follows mouse hover and pen samples; hidden
  with Alt, during navigation drags and outside the viewport. §3 / §4 describe no inner
  ring, so there is none.
- **TD-007 resolved**: the multires smoke's scripted edits go through a
  `StrokeRecorder` onto the history. The Edit menu names every brush's stroke.

Evidence (RTX 3080 Laptop, local):
- Debug and release 261/261 ctest (253 before; +8 operator and engine-hook test cases),
  MSVC warnings as errors; gcc 15 `-Wshadow -Werror` syntax check of every changed
  file; clang-format; every file under 800 lines; `cumadh_core` / `cumadh_sculpt` untouched
  by Qt or Vulkan.
- Mutations (executables deleted before each build): of 16 brush mutants, 15 are killed
  by the position golden; the 16th (Imprint applying every dab) survives it, because
  its fixture is one click, and is killed by the Imprint operator test. The image half (`cumadh
  --golden-brushes`) killed none of the 5 mutants tried with it (Pinch pushing, Flatten
  per dab, Spray scattering 2, Imprint every dab, Fill at half gain): its tolerance
  (mean ≤ 2 levels, ≤ 1 % of pixels over 24) is far above what a changed brush shape
  does to a stroke covering 0.3 % of the 200x150 image (the Pinch mutant: mean 0.081,
  no pixel over 24). It guards the rendering; the positions guard the brushes (open
  question).
- Real app (release, scratch profile, SendInput; frames in the scratchpad
  `brushes2/shots/`): quad_sphere.obj, Shift+D x3, one stroke with each of the 17
  brushes chosen through Sculpt menu mnemonics (`t01`-`t18`), Ctrl+Sculpt then Fill,
  Shift over a ridge (smoothed), the ring following hover at each brush's Size; curve
  editor by keyboard only from the viewport (`k01`-`k05`: 31 Tabs to the editor, point
  3 raised with Shift+Up, moved with Right, Insert added point 4, Delete, End, Tab out
  to Preset, Down x4 chose Sharp, Shift+Tab back onto the last point); a Sharp-falloff
  stroke, Ctrl+Z ("Undid Sculpt Stroke"), Ctrl+Y, Alt+F4.
- CI: not run. GitHub refused to start the jobs (account billing / spending limit,
  LESSON-TEST-016); rerun when that is fixed.

### M2 slice 5: sculpting end to end: stroke worker, first brushes, undo (ADR-010, ADR-011, 2026-09-30)

- **Undo merged** (branch `m2-undo`, now ADR-010; the BVH kept ADR-009). One
  canonical-final mechanism: `setPositions` stores `smoothed + frame * detail`, so the
  undo branch's rewrite in `StrokeRecorder::endStroke` is gone. Undo writes go through
  `MultiresMesh::verticesWritten` (edit recorded for local re-smoothing, BVH leaves
  dirty and refit); level restores give back the BVH state (a stale level put back
  re-smooths in full; undoing Delete Lower Levels restores the old base's BVH order).
- **Stroke pipeline** (ARCHITECTURE §3, ADR-011): `app/stroke_controller.h` reads the
  recorded pen/mouse samples and queues a stroke (press to release) for
  `sculpt::StrokeWorker`, a Qt-free thread that runs `sculpt::StrokeEngine` (sampler,
  ray from the camera copied at the press, BVH ray cast and gather, falloff LUT x
  strength x pressure x (1 − freeze = 0), average normal and neighbour means from the
  leaves around the dab, operator, `recordBefore`, `setPositions`) and sends one patch
  per drained batch straight to the render thread. Navigation keeps priority (the
  scheme's bindings are checked at the press); Alt mid-stroke ends the stroke
  (MUDBOX_PARITY §2); Ctrl inverts, Shift smooths. The finished stroke's delta returns
  by a queued call and goes on the `UndoStack` in `LevelController`, which now owns the
  history: Edit > Undo (Ctrl+Z) / Redo (Ctrl+Y, and Ctrl+Shift+Z as a second remappable
  command) with the command's name and enabled state; level commands are undoable and
  the delete confirmations are gone. Undo and redo run on the level worker under the
  viewport's mesh lock, then patch or re-upload the shown level. One writer per mesh:
  strokes refused while a level job or undo runs, and those refused while a stroke is in
  flight.
- **Brushes** (`sculpt/ops/`, MUDBOX_PARITY §3): Sculpt (average normal, Size 15,
  Strength 25, `kRate` 0.1 of the radius per full-weight dab: a default stroke raises a
  ridge about 0.17 of the radius on the golden sphere), Smooth (umbrella Laplacian of
  world positions, gain 2), Grab (latches at the first hit, moves in the view plane;
  Size 30, Strength 100: §3 names no Smooth or Grab defaults). Sculpt Tools panel
  (buttons, Size and Strength sliders and boxes, Tab stops), Sculpt menu with the brush
  commands (remappable, no default keys) and §8 B / M then drag, Ctrl+MMB / Ctrl+RMB drag.
- **GPU patches in the frame**: patch copies are now recorded at the start of the next
  frame's command buffer (per-slot staging buffer, `gpu::Device::recordRegionCopies`)
  instead of a waited submission, which had queued behind the frame waiting for the
  swapchain image (every patch waited a vsync: 16 ms at 60 Hz). Patches that arrive
  while the render thread waits for its fence and image go into that frame.
- **Golden tests** (PRD M2 criterion 1): `tests/golden/brush_<id>.json` (a recorded
  stroke, camera, preset and the positions it leaves on the level-3 quad sphere;
  `sculpt/stroke_fixture.h`), checked per vertex in `cumadh_headless` (tolerance 1e-5 world
  units, a thousandth of an edge; bit-exact locally), and `cumadh --golden-brushes`
  (ctest `cumadh_golden_brushes`, gpu) renders them and compares with
  `tests/golden/brush_<id>.png` (200x150 reduction of the central 4:3 frame; mean
  difference ≤ 2 levels, ≤ 1 % of pixels over 24). `tools/regen_golden.py brushes
  [--images]`. Smooth's fixture smooths the Sculpt ridge (`"after"`).

Evidence (RTX 3080 Laptop, 32 GB, local):
- Debug and release 253/253 ctest (201 before the slice; +34 undo tests from the
  branch, +4 merge tests, +11 sculpt tests, `cumadh_golden_brushes`, `cumadh_bench_stroke_small`).
- Mutations, each killed (executables deleted before each build): undo writes skipping
  `verticesWritten`, `setPositions` storing the brush position, a stale restored level
  not re-smoothed in full, undo of Delete Lower Levels keeping the new base's order, the
  recorder re-recording, undo not marking levels above stale; Sculpt ignoring Ctrl,
  Smooth doing nothing, Grab re-gathering (hangs: reads an empty latched set), the dab
  region skipping neighbour leaves, world radius at the focus distance, the worker
  never patching the last batch, recording after writing, falloff ignored, Sculpt along
  the view instead of the average normal.
- PRD M2 criterion 4 end to end: 200 random strokes (all three brushes, random levels
  of a 384-quad sphere, level steps between them) through the `StrokeWorker`, pushed on
  the `UndoStack`, all undone: every level bit-exact; all redone: the end state
  bit-exact. `cumadh --bench-stroke` also undoes its 20 strokes on the 5 M-face level and
  compares bit for bit: restored in every run.
- Latency (`cumadh --bench-stroke 5000000`, release, level 5 of a 4 900-quad torus, 5.0 M
  faces, 20 Sculpt strokes of 120 synthetic mouse samples at 200 Hz through Qt's input
  path, brush radius 2 % of the diagonal, 165 Hz panel, two runs):

  | Measure | p50 | p95 | max |
  |---|---|---|---|
  | Pen sample to patch handed to the render thread (worker: dabs, record, patch) | 3.8-3.9 | 8.4-8.7 | 16-18 |
  | Pen sample to submission of the frame that copies and shows it | 8.4-11.4 | 15.3-16.8 | 23 |
  | of which waiting on the render thread | 4.2-7.2 | 9.9-10.7 | 17 |

  Milliseconds. The worker's part meets PRD §5's 16 ms with room (1.3 ms per dab,
  1.9 ms per patch). End to end it is at the budget on a 165 Hz panel and bounded by the
  display on a 60 Hz one (same benchmark on the 60 Hz external monitor: p50 12.3, p95
  33.9): FIFO present blocks the render thread for up to a frame, and a patch that just
  misses a frame waits for the next (open question below).
- Golden images looked at (frames in the scratchpad `brushes/golden/`): Sculpt a
  raised curved ridge thinning with pressure, Smooth the same ridge flattened (height
  0.0066 -> 0.0033 in one pass), Grab a horn pulled out of the silhouette.
- Real app (release, scratch profile, SendInput): quad_sphere.obj, Shift+D x3, Sculpt
  stroke (ridge), Ctrl+Sculpt (groove), Smooth x3 over half the ridge (visibly flatter
  there), Grab at the silhouette (horn), Ctrl+Z x2 (status "Undid Smooth Stroke", horn
  gone), Ctrl+Y ("Redid Smooth Stroke"), Ctrl+Z x12 (back to the plain base, "Undid Add
  Level", level 0 of 0-0), Alt+F4 exit 0. A duplicate mnemonic (Sculpt / Adjust Brush
  Size both S) made Alt+C, S cycle instead of choose; fixed (Si&ze).

### M2 slice 3: BVH, dirty leaves, partial GPU updates, local re-smoothing (ADR-009, 2026-09-30)

- `core/bvh`: a BVH over the base faces (implicit median split, deterministic, built on
  up to 16 threads for large bases), cut per level (leaves of at most 1024 faces, or one
  base face); raycast (nearest hit, barycentrics) and gather (vertices in a sphere);
  vertex ownership and slot order (a leaf is one contiguous range); dirty flags and
  neighbours per leaf; vertex patches (dirty leaves and neighbours, normals recomputed
  as a full upload does). Tumble-on-object picks through it; the linear-scan raycast is
  gone. The shown level keeps a BVH (12 bytes per vertex, in the memory estimate).
- Local re-smoothing: an edit records the base faces owning the moved vertices; stale
  levels recompute only within `resmoothReach` rings (at most 3 base-face rings from the
  base, 2 from level 1 up) with stencils that replicate OpenSubdiv's, bit for bit. Over
  half the base, or non-manifold, falls back to the full refiner.
- GPU: levels upload in slot order; `VulkanViewport::markDirty(object, level, leaves)`
  queues a patch that the render thread merges per frame and copies with
  `gpu::Device::uploadRegions` (one `vkCmdCopyBuffer` per buffer, a region per leaf).
  The level controller builds a level's BVH on its worker before uploading it.
- Floating point: `cumadh_core` and `cumadh_sculpt` compile with `-ffp-contract=off` (gcc,
  clang) and `/fp:precise` (MSVC; the release libraries disassemble to no FMA). The
  golden stroke's float fields now match exactly on all three CI platforms; the time (a
  double through `std::hypot`) differs by 1-2 ulp on macOS and Linux, so it keeps a
  4-ulp tolerance.

Evidence (RTX 3080 Laptop, 32 GB, local, release unless stated):
- Debug and release 201/201 ctest (187 before: 3 linear-raycast tests replaced by 15
  BVH, patch and re-smoothing test cases, `cumadh_smoke_dirty_upload`, `cumadh_bench_dab_small`).
  `cumadh --smoke-dirty-upload`: a dab patched in and the whole level uploaded again give
  identical frames (no pixel differs, shaded and with the wireframe) that differ
  from the frame before by 2.2 % and 1.9 %; the patch covered 17.7 % of level 3. It also
  passes on CI Linux (lavapipe).
- Mutations, each killed by a test (executables deleted before each build,
  LESSON-BUILD-009): re-smoothing one ring short, edge faces out of order, vertex walk
  from the wrong face, frames not rewritten, edits not recorded; BVH split along one
  axis, a rank dropped from the tree, no tie-break, refit without neighbours (needed a
  new small-leaf test: the first refit test's two big leaves never shared a vertex);
  patches without neighbours; patches never applied, positions not in slot order (both
  fail the GPU smoke).
- Dab latency (`cumadh --bench-dab`, torus, dab radius 2 % of the diagonal, 200 dabs, one
  per frame; the work runs on the UI thread where the stroke worker will run it):

  | Level (faces) | Moved / patched vertices (p50) | Raycast | Gather | Displace | Apply | Normals | Upload | CPU edit + upload | GPU frame |
  |---|---|---|---|---|---|---|---|---|---|
  | 5 (5.0 M), run 1 | 3 635 / 26 399 | 0.10 / 0.23 | 0.11 / 0.15 | 0.04 / 0.06 | 0.85 / 1.04 | 1.91 / 2.48 | 2.77 / 4.31 | **5.67 / 6.15** (max 16.6) | 2.0 / 2.9 |
  | 5 (5.0 M), run 2 | 3 635 / 26 399 | 0.09 / 0.31 | 0.10 / 0.16 | 0.04 / 0.06 | 0.82 / 1.09 | 1.98 / 2.70 | 2.60 / 4.53 | **5.65 / 8.31** (max 18.2) | 2.0 / 7.1 |
  | 6 (40.1 M) | 29 000 / 138 880 | 0.37 / 0.81 | 0.62 / 1.02 | 0.20 / 0.31 | 4.37 / 5.67 | 10.6 / 14.5 | 4.72 / 9.72 | **20.4 / 26.8** (max 31.2) | 14.8 / 15.4 |

  Milliseconds, p50 / p95. PRD §5 (16 ms at 5 M): **met**, p95 6.1-8.3 ms; the rare
  maxima are uploads that waited for frames in flight. At 40 M the p95 is over 16 ms:
  the dab moves 8 times as many vertices, and patches and normals work on whole
  4096-face leaves, five times the moved set (TD-006). The upload includes the wait for
  frames still reading the buffers.
- Re-smoothing after a level-1 edit (`cumadh_multires_bench`, 10 000-quad torus): levels
  2-5 in 0.015 s instead of 3.71 s (34 332 vertices recomputed); levels 2-6 in 0.044 s
  instead of 17.9 s (137 373 of 41 M). Results bit-identical (tests).
- Memory (`cumadh_multires_bench --levels 6 --ignore-available 1`, 8.6 GB free): each level
  grew by 94.6-97.7 % of its estimate (arrays plus BVH; the previous level's BVH is
  freed as the new one is built), all six levels by 99.8 %. The build's peak came in at
  72.5 % of estimate plus transient at every level in this run, where slice 1 measured
  100.1 %; not investigated, and the guard errs on the safe side (open question).
- Cost at import: a generated 20 M-triangle torus loads in 1.6 s instead of 0.33 s (the
  base BVH: 1.4 s for 10 M faces on 16 threads, 4.9 s on one) and uploads in 1.64 s
  instead of 1.11 s (reordering into slots); it renders at the same rate (273 fps off
  screen). Level 6's BVH builds in 0.65 s.

### M2 slice 1: multires foundation (ADR-008, 2026-09-29)

- `core/multires`: `MultiresMesh` (base + Catmull-Clark levels by OpenSubdiv Far,
  vcpkg `opensubdiv` 3.5.0, no port features), per-level smoothed positions, tangent
  frames and detail offsets (the implicit base layer), lazy re-smoothing of stale
  levels, add / delete highest / delete lower / step, memory estimate and budget guard.
  `SceneObject::mesh` is a `MultiresMesh`; drawing, framing and picking use the active
  level.
- App: Mesh > Add New Subdivision Level (Shift+D), Step Up/Down a Level (Page Up/Down),
  Delete Highest Level, Delete Lower Levels (MUDBOX_PARITY §7, §8, §11), remappable.
  Commands act on the Objects panel's current object, else the first. Levels build and
  re-smooth on a worker thread and upload in a render-thread job; the level shows in the
  status bar and in the Objects panel (a keyboard-readable label). Over the budget,
  Shift+D is refused with the estimate. The budget is automatic (3/4 of RAM and of the
  GPU's largest device-local heap) or set in preferences.ini (`multires/memoryBudgetMiB`,
  `multires/gpuBudgetMiB`); there is no Preferences page for it yet.
- Object names are de-duplicated as `Eye`, `Eye_02` ... `Eye_99`, `Eye_100` (user
  decision 2026-09-29).

Evidence (RTX 3080 Laptop, 32 GB, local):
- Debug and release 166/166 ctest (144 before, plus 19 multires tests, the naming test,
  `cumadh_smoke_multires` and `cumadh_multires_bench_small`). Each multires test was shown to
  fail under a mutation: world-space detail, frames not recomputed, no re-smoothing,
  step-wise propagation, EDGE_ONLY boundaries, bilinear UVs, tangent from the last face,
  the estimate without frames, the budget without the transient peak. `cumadh
  --smoke-multires` fails when the level upload is skipped.
- Memory (`cumadh_multires_bench`, release, 10 000-quad torus, private bytes):

  | Level | Quads | Estimate (MiB) | Process grew (MiB) | Estimate + transient | Peak grew | Build |
  |---|---|---|---|---|---|---|
  | 4 | 2 560 000 | 205.1 | 205.5 (+0.2 %) | 513.9 | 514.5 (+0.1 %) | 1.4 s |
  | 5 | 10 240 000 | 820.3 | 822.0 (+0.2 %) | 2 055.7 | 2 057.4 (+0.1 %) | 7.2 s |
  | 6 | 40 960 000 | 3 281.2 | 3 287.6 (+0.19 %) | 8 222.6 | 8 229.1 (+0.08 %) | 36.8 s |

  All six levels: 4 373.9 MiB estimated, 4 382.6 used (+0.20 %). Level 6 was measured,
  not extrapolated: the machine had about 6 GB of RAM free, so it ran with
  `--ignore-available 1` and paged (private bytes count paged memory, so the comparison
  holds; the build time includes paging). Re-smoothing levels 2-6 after a level-1 edit:
  19.9 s. Quad, triangle and UV bases (1 M faces, level 1): peak within 1.3 % of the
  estimate. The refiner's transient (about 500 bytes per vertex of the level below)
  makes the peak while adding level 6 2.5 times the level's own size.
- Propagation (PRD M2 criterion 5): the core test and `cumadh --smoke-multires` sculpt
  ripples at level 5, bump level 2 and step back up: the level-5 offsets in their frames
  change by 6e-8, the bump rises 0.1992 of 0.2 at level 5, nothing changes beyond its
  reach, and the steepest change across a level-5 edge (0.513 per unit) is the bump's
  own analytic slope (0.513). Frames (`build/smoke-multires/`, from `--smoke-output`):
  `multires_10_level5-detail.png`, `multires_14_level2-after-edit.png` (the bump in
  profile on the right), `multires_17_level5-after-level2-edit.png` (the bump smoothly
  under the unchanged ripples). Inspected: the level-2 bump is there at level 5, smooth,
  with the ripples running over it.
- Real app, scratch profile, real keys (SendInput): Shift+D twice, Page Down, Page Up,
  Alt+M opens the Mesh menu, Tab from the viewport reaches the Objects list and then the
  level label (focus frame seen); both indicators read "quad_sphere: level 2 of 0–2";
  Alt+F4 exits 0.
- UI responsiveness: building and re-smoothing never run on the UI thread. Uploads run
  on the render thread; while one runs the viewport draws no frames (release: 0.2 s for
  level 5 of the quad sphere, 3.1 M triangles; a 41 M-quad level about 5 s, extrapolated
  from the 20 M-triangle benchmark upload of 1.1 s).

M2 acceptance (PRD §6):

| # | Criterion | Status |
|---|---|---|
| 1 | Golden-image test per brush | **pass locally for all 17** (slices 5 and 6): positions per vertex (cumadh_headless, tolerance 1e-5) and rendered images (`cumadh_golden_brushes`, gpu). The image half is loose (see slice 6 mutations); CI has not run slice 6 (billing) |
| 2 | Brush latency ≤ 16 ms at 5 M polys | **borderline end to end, pending the user's reading of PRD §5**: the stroke worker's part passes (pen sample to patch p95 6-7 ms in the review's run, 8.4-8.7 ms in slice 5); pen sample to the submission of the frame that shows it p95 15.7-16.5 ms at 165 Hz, display-bound at 60 Hz (p95 34 ms). Whether the 16 ms includes waiting for the display is the user's call. "CI-reported on Windows" is not possible yet: the Windows runners have no GPU |
| 3 | 10 k-quad base to level 6 within 10 % of the estimate | **pass**, measured: +0.19 % retained, +0.08 % peak (slice 1); with BVHs (slice 3) −3.4 % retained at level 6, −0.2 % all levels, peak −27.5 % |
| 4 | Undo of 200 strokes bit-exact | **pass**: 200 random strokes through the stroke worker, undone and redone, bit-exact on every level (headless); 20 strokes at 5 M faces in the real app, bit-exact (`--bench-stroke`) |
| 5 | Edit level 2, step to 5: smooth propagation, detail kept | **pass**: numeric (core test and smoke) and pictures inspected; a side-by-side with Mudbox is left to the user |
| should | Topological symmetry on a mirrored-but-asymmetric-UV head mesh | **passes on a generated head proxy; no real head mesh tested** (symmetry section above) |
| deliverables | Symmetry X/Y/Z world, local, tangent, topological; steady stroke, spacing, smoothing | **in**: symmetry (ADR-012); steady stroke, spacing and smoothing in the sampler (slice 5) and, since the review fixes, in the Sculpt Tools panel |

Open in M2: "Recompute subdivision" (§7), creases, a Preferences page for the level
memory budget, levels in `.cumadh` (M6). Open questions (user): every brush
default but Sculpt's, and the Smooth gain, were chosen without Mudbox numbers (§3 gives
none; slice 6 table); whether the image goldens should be tightened to catch brush
shape changes (they need cross-GPU data first); whether PRD §5's 16 ms includes waiting
for the display (see slice 5). CLAUDE.md names OpenSubdiv 3.6; the vcpkg baseline has
3.5.0 (open question for the user: moving the baseline rebuilds every package, Qt
included, LESSON-BUILD-003).

**M1 (viewport, navigation, mesh display): in progress on branch `m1`.** Done: slice 1
(render foundation: RHI, matcap renderer, camera, import by extension, `tr()` + en/ga),
PLY/STL/FBX import, slice 3 (navigation, hotkeys, preferences) and slice 4 (tablet
input, viewport benchmark):

- Qt-free navigation in `core/scene/navigation.h` (tumble/track/dolly/wheel/ortho/pick
  maths), `core/input/` (JSON navigation schemes Maya/ZBrush/Blender, gesture
  controller, hotkey map with conflicts + JSON import/export), `core/json/` (small
  RFC 8259 reader/writer; no new dependency), CPU ray-mesh pick (`core/mesh/raycast.h`).
- App: `ViewportNavigator` (Qt events -> controller), `HotkeyManager` (every command a
  QAction, persisted to `<AppConfigLocation>/hotkeys.json`), Preferences (Interface +
  Hotkeys pages), Camera panel (FOV, clipping, bookmarks), `cumadh --smoke-nav`.
- Tablet: Qt-free `core/input/pointer_sample.h` + `input_recorder.h` (ring buffer the
  UI thread records into; M2's stroke queue reads it), `app/viewport/pointer_input.h`
  (QTabletEvent/mouse -> samples, mouse = pressure 1.0), Tablet Diagnostics panel
  (Ctrl+Shift+T), Preferences > Tablet (Windows Ink / Wintab, `platform/tablet_api.h`),
  `cumadh --smoke-tablet`.
- Benchmark: `cumadh --bench-render [--bench-generate N] [--bench-frames N] [mesh]`, JSON
  on stdout; ctest `cumadh_bench_render_small` (label `bench`, not run in CI).

All M1 code is in. What remains is the user's hands-on checks (below): tablet hardware,
the §2 feel check, and a Mac.

**M1 started before M0 closed (user exception, 2026-09-27):** M0 criterion 3 still needs
one manual `cumadh --smoke` on a real Mac. Everything else in M0 passes (below).

## Multi-object import (ADR-007, 2026-09-28)

User decision: FBX imports as separate objects by default, with an option to combine.
`io::importScene` returns a `Scene` of named objects (`core/scene/scene.h`); FBX gives
one per mesh node (hierarchy order, node transforms baked, mirrored winding flipped,
instances once per node, names made unique as `Eye`, `Eye_02` … `Eye_99`, `Eye_100`, user decision 2026-09-29); OBJ/PLY/STL give one
object named after the file (OBJ groups not split). File > Import shows an Import
Options dialog for FBX with "Combine into one mesh" (remembered in `preferences.ini`,
`import/combineObjects`), keeping the native file dialog. New Objects panel (View >
Objects Panel): names and a visibility check box, Space toggles (§11). Each object has
its own GPU buffers and draw call; A/F frame the visible objects; tumble-on-object picks
any visible object.

Evidence (RTX 3080 Laptop, local): debug and release 141/141 ctest; `cumadh --smoke-nav`
now also checks a two-object scene (both drawn, A frames both, the pivot click lands on
the second, Space in the panel hides it and A frames the first), each check shown to
fail under a mutation (draw one object, frame hidden objects, pick only the first, no
Space override), as are the FBX name, combine and UV-padding tests. Real app, scratch
profile, keyboard only: `tools/gen_fbx_scene.py` snowman (5 objects) imported separate
and combined, Head hidden from the panel, the combine choice offered again checked. A
743-object Kitbash3D FBX: 710 fps off screen. 20 M bench: 278.7 fps off screen, 163.1
on screen (1503x1119).

## Review fixes: render thread and multi-object import (2026-09-29)

The independent review of 7f9141e..7d26d52 found three blockers; all fixed, each with a
check shown to fail without its fix:
- **Focus on item views.** Windows 11 draws no focus frame on list/table items (Tab into
  the Objects panel changed 0 pixels). `ItemDelegate` (`app/item_delegate.h`) draws a
  2 px black-or-white frame on the Objects list, Camera bookmarks and hotkey table;
  `cumadh --smoke-nav` checks every Tab-reachable item view: Objects 2430 px changed at
  5.67:1, bookmarks 2322, hotkeys 3930 (without the frame: 0, fails). Real app, scratch
  profile, real Tab key: frame seen on Objects and Bookmarks.
- **Object naming O(1).** `NameAllocator` replaces `uniqueObjectName` (4 000 same-named
  FBX nodes took 66 s): 10 000 in about 0.2 s debug, test bound 2 s.
- **Dead code** removed: `VulkanViewport::runOnRenderThread`,
  `ImportOptionsDialog::combineCheckBox`.

Follow-ups, all done: transactional `setScene`, fresh frame state after jobs, stale
render-thread reports dropped, bounded waits (10 s; a stuck thread is detached and
leaked, ADR-006), a stop check between objects in start-up uploads, luminance-based
selection fill, a separate "too many face corners" combine error, an `indexFit` test,
neutral Import Options text. New ctest `cumadh_smoke_render_thread` (gpu): 12-object
upload stopped after 423 ms of 6.1 s (5 s without the fix). The review's stress harness,
run against this code: PASS, 0 check failures, 0 validation errors (single 3 M-triangle
object: closing joined after 139 ms here because the stop landed before the upload;
mid-object it still takes the object's full upload, TD-001). Debug and release 144/144
ctest.

**Hands-on Mac check (user):** on a real Mac (`macos-clang-debug`), run `cumadh
--smoke-render-thread` and `cumadh tests/data/quad_sphere.obj`; minimise the window, cover
it with another window for a minute, restore it, then close it. Cumadh must keep drawing
after restore and quit within a few seconds with no "did not stop within" error in the
log. Whether MoltenVK blocks present for an occluded window is unverified (ADR-006).

## Render thread (ADR-006, 2026-09-28)

The viewport renders on its own thread (TD-002 resolved): `VulkanViewport` is a plain
`QWindow`; `app/viewport/render_thread.h` creates the device on the window surface and
owns the swapchain (`gpu/swapchain.h`, FIFO), command buffers and renderer. The UI
thread hands over camera/display state under a lock and posts jobs (mesh uploads now,
M2's partial uploads next). Evidence (RTX 3080 Laptop, laptop panel, release):

| 20 M-triangle bench | UI thread (before) | Render thread |
|---|---|---|
| On screen fps (vsync 165 Hz) | 163.8 | 163.7 |
| Off screen fps | 287.5 | 280.5 |
| UI timer lateness on screen, p95 / max | 11.2 / 23.5 ms | 0.9 / 2.2 ms |
| UI blocked by the off-screen phase | 1.05 s | p95 0.8 ms, max 7.8 ms |

Over 8 interleaved A/B pairs on a busy machine (medians): UI lateness p95 12.6 -> 1.0 ms,
max 37 -> 16 ms. Debug and release 132/132 ctest, validation clean. Real app (scratch
profile, LESSON-TEST-006): quad sphere and a 5 M-triangle torus imported, tumbled,
resized, minimised, restored, closed (exit 0).

## M1 review follow-ups (2026-09-28)

The independent review found M1 mergeable; its follow-ups are fixed, each with a test
shown to fail without the fix: JSON duplicate keys in O(n) (100 000 keys: 127 s -> well
under 3 s in debug), nesting-limit test, locale-independent JSON numbers, 1 MiB cap on
hotkey and scheme files, non-finite positions refused by every reader, `Camera::frame`
safe on non-finite boxes, bounded PLY reserve and "not enough memory" instead of a
crash, comma key bindable, canonical key names in conflict checks, conflicts in a saved
`hotkeys.json` cleared on load (first binding kept, warning logged), unique mnemonics
(checked in `cumadh --smoke-nav`), the shortcut prompt refusing Tab/Shift+Tab, focus
frames on keyboard-readable labels, Camera panel edits writing back only their own
field, and dead code removed. Debug and release: 132/132 ctest. The deferred items are
costed in `TECHNICAL_DEBT.md` (TD-001..005).

Hotkey table selection (user decision 2026-09-28: strengthen it). Windows 11 drew
`#f5f5f5` on `#ffffff` (1.09:1, the same as hover) and `#393939` on `#2d2d2d` in dark
(1.19:1). `SelectionDelegate` (now `ItemDelegate`) fills selected rows with the palette Highlight
(lightness-adjusted to reach 3:1 against Base if an accent is too faint) and black or
white text. Measured by `cumadh --smoke-nav` in both schemes, which now fails below a 3:1
fill or 4.5:1 text: light `#0067c0` on `#ffffff` 5.67:1, white text 5.67:1; dark
`#0078d4` on `#2d2d2d` 3.04:1, black text 4.64:1. Hover stays faint.

Tumble on object (user decision 2026-09-28: match Mudbox). The pivot click no longer
pans: `Camera::pivot` is separate from the focus, the click sets only the pivot, and
tumbles orbit eye and focus about it. Dolly still goes toward the focus (view centre).
Debug and release: 135/135 ctest.

## M1 slice 4 evidence (Windows, RTX 3080 Laptop, local, 2026-09-28)

- Debug and release, `/W4 /WX`: 119/119 ctest each, including `cumadh_smoke_tablet` and
  `cumadh_bench_render_small`.
- `cumadh --smoke-tablet`: 69 synthetic pen/eraser/mouse events through
  `QWindowSystemInterface` recorded exactly as sent (pressure 1.7 and -0.2 clamped to
  1 and 0; no duplicate mouse samples from Qt's pen-to-mouse synthesis), 200 events/s,
  panel opened by its hotkey and showing the latest pressure; Wintab switch tried and
  refused here (no `wintab32.dll`), Windows Ink kept. A mutation (recording synthesized
  mouse events) makes it fail.
- Real Windows input: Ctrl+Shift+T opens the panel; a left drag shows Mouse, pressure
  1.000, ~60 events/s and the graph; Tab reaches every value (highlight frame) and
  Clear; Preferences > Hotkeys lists "Tablet Diagnostics  Ctrl+Shift+T" (remappable).
- Benchmark, release, 1503x1119, 4x MSAA, matcap + grid, 300 frames orbiting:

  | Mesh | Load | Upload | GPU memory | GPU ms/frame | Uncapped fps | Vsync fps |
  |---|---|---|---|---|---|---|
  | 20.0 M-triangle torus (generated) | 0.33 s | 1.11 s | 610 MiB | 3.3 (p95 4.1) | 274 | 162 (165 Hz panel) |
  | 20.0 M-triangle OBJ (637 MB, `tools/gen_test_meshes.py torus 3163`) | 3.6 s | 1.16 s | 611 MiB | 3.3 | 286 | 162 |
  | 40.0 M-triangle torus (20 M quads) | 0.54 s | 2.03 s | 1221 MiB | 6.8 | 143 | 127 |

  M1 criterion 1 passes on the stand-in GPU with ~9x headroom. Uncapped = frames into an
  unpresented image, one at a time (the viewport presents FIFO only).

## M1 slice 3 evidence (Windows, RTX 3080 Laptop, local, 2026-09-28)

- Debug and release, `/W4 /WX`: 105/105 ctest each, including `cumadh_smoke_nav` (gpu).
  CI run 36387892710 green on all four jobs (clang-format, Windows, macOS, Linux).
- `cumadh --smoke-nav tests/data/quad_sphere.obj`: 13 steps through Qt's input pipeline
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
| Alt+LMB tumbles about the focus point; speed as Mudbox | **auto**: orbits about the pivot (last framed / clicked point), which keeps its pixel and eye distance; 0.5°/px, model follows cursor. **User**: feel of the rate |
| Alt+MMB tracks in the screen plane | **auto**: point under the cursor stays under it |
| Alt+RMB dolly, "horizontal in, vertical out" | **auto**: right/up in, left/down out, e-fold per 200 px, never crosses focus. **User**: confirm this reading of the directions and the rate |
| Wheel dollies toward cursor (pref: centre) | **auto**: both modes, 0.9x per notch. **User**: rate |
| `F` frames selected, `A` frames all | **auto** via hotkeys. No selection until M3, so F frames the one object (same as A) |
| Alt+MMB click sets pivot on surface ("Tumble on object") | **auto**: pivot lands on the surface and the frame does not change (0 % of pixels); the next tumble keeps the picked point on its pixel (≤ 1 px). Works the same in ortho. Track/dolly/wheel leave the pivot in place; `F`/`A` reset it to the framed centre; bookmarks store it. **User**: side-by-side feel |
| Ortho presets (numpad / View menu); Space toggles | **auto**: six axes, Num+1/3/7 (Ctrl = opposite), Space |
| Bookmarks Ctrl+1..9 store, 1..9 recall; panel lists them | **auto**: round-trip, identical picture; Camera panel lists 1..9. Not saved with the scene until `.cumadh` (M6) |
| FOV and clipping editable in camera properties | Camera panel spin boxes; **user**: not covered by an automated test |
| Navigation works outside strokes; Alt mid-stroke ends the stroke | **auto** (M2 slice 5): the navigation scheme's bindings win at the press; Alt pressed during a stroke (key event, or a sample with Alt held) ends it. **User**: feel with a pen |
| ZBrush / Blender presets in Preferences > Interface; hotkey table follows | **auto**: scheme parsing/matching, Blender MMB tumble in smoke; table rows follow the chosen scheme |

## M1 acceptance checklist (PRD §6)

| # | Criterion | Status |
|---|---|---|
| 1 | 20 M-poly OBJ ≥ 30 fps on RTX 4060 / M2, matcap | **pass on RTX 3080 Laptop** (stand-in for the 4060, user decision): 20 M-triangle OBJ 286 fps uncapped, 162 vsync. **User**: run on an M2 (below) |
| 2 | Navigation checklist (MUDBOX_PARITY §2) | automated items pass (table above); needs the user's side-by-side feel check |
| 3 | Tablet pressure 0–1 (Wacom, Apple Pencil-class) | recording, clamping and panel **auto** (synthetic events); **user**: real pens, steps below |
| 4 | Hotkeys remappable and persisted | **pass**: remap, conflicts, import/export, persisted and reloaded (unit + real input) |

## Hands-on checks for the user (M1 criteria 1 and 3)

Tablet, Windows (a Wacom, or any Windows Ink pen), release build:
1. `build\windows-msvc-release\src\app\Release\cumadh.exe tests\data\quad_sphere.obj`,
   then Ctrl+Shift+T (View > Tablet Diagnostics).
2. Hover the pen over the viewport: Device "Stylus", Pointer "Pen tip, hovering",
   tilt changes as you lean the pen. Press lightly, then hard: Pressure runs from about
   0.0 to 1.000 and the graph follows; lifting shows "released" and 0.000.
3. Flip to the eraser end: Pointer "Eraser". Event rate: 100-250 per second is typical.
4. Edit > Preferences > Tablet: choose Wintab, OK. With the Wacom driver installed the
   panel's Tablet API line reads "Wintab" (no restart); repeat step 2. Without it Cumadh
   warns and stays on Windows Ink. Set it back to Windows Ink afterwards.
5. Alt+pen drags must still tumble/track/dolly (pen input also reaches navigation).

Apple Pencil-class device on a Mac (Sidecar iPad, or a Wacom): build `macos-clang-release`,
run as in step 1, repeat steps 2-3 (Preferences > Tablet says there is nothing to choose).

Benchmark on an M2 (and an RTX 4060 if one is available): `cumadh --bench-render
--bench-generate 20000000` in a release build; `offScreen.fps` and `onScreen.fps` must be
at least 30.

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
  The RHI loads function pointers from Qt's `vkGetInstanceProcAddr` (ADR-005) and, since
  ADR-006, creates its own device and swapchain on a render thread. Debug
  builds enable the Khronos validation layer when installed and `--smoke*` fail on its
  errors.
- **Shaders:** GLSL in `shaders/`, compiled by vcpkg's `glslc` (host tool) and embedded.
- **Dynamic triplets** so Qt is LGPL-dynamic. Warnings are errors on Cumadh targets.
- **macOS MoltenVK:** `brew install molten-vk`; untried on a real Mac.

## Smoke tests by platform

| Platform | CI runs `--smoke` / `--smoke-render`? | Why |
|---|---|---|
| Linux | yes | Mesa lavapipe under `xvfb-run` |
| Windows | no (`-LE gpu`) | no GPU on GitHub runners; run locally |
| macOS | no (`-LE gpu`) | no usable Metal device for MoltenVK on runners |

## Open

- §2 feel check with Mudbox side by side: tumble 0.5°/px, dolly direction and rate,
  wheel 0.9x/notch (all in `NavigationSettings`); whether Mudbox also keeps a picked
  pivot fixed in the world when tracking (Cumadh does, per §2 "last framed / clicked").
- Irish (`cumadh_ga.ts`): the navigation, hotkey, preferences, tablet and benchmark
  strings are untranslated (lupdate marks them unfinished).
- Tablet API switch and tablet-event injection use Qt private API (`Qt6::GuiPrivate`);
  recheck both when moving to a new Qt minor version.
- macOS manual `cumadh --smoke` / `--smoke-render` on a real Mac (M0 #3).
- Import on the UI thread, no crash-handler test, untranslated core error strings:
  `TECHNICAL_DEBT.md` TD-001, TD-003, TD-004 (TD-002, the render thread, and TD-005, the far
  clip, are resolved).
- Multi-object import: the Irish strings for the Objects panel and Import Options are
  untranslated like the rest. (FBX units as the file has them: user decision
  2026-09-29, `notes/claude-project-profile.md`.)
- Render thread: a surface or device loss stops the viewport with a message (no
  automatic restart); closing during a long upload of one large object waits for that
  object (LESSON-PERF-003, TD-001); MoltenVK / Wayland present blocking unverified
  (hands-on Mac check above).
- Windows log path uses the narrow code page (non-Latin profiles log to stderr only).
