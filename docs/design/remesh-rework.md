# Remesh rework: spec for review (2026-12-03)

Status: **approved 2026-12-03** (owner): the §2 targets as written, adaptive density on by
default, the six slices of §4 as one phase ending in the owner's hand test. Building.

Owner's report (hand test, 2026-12-03, two screenshots of the Head starter): "remesh is all over
the place - 1st image, default remesh on head, 2nd image with guide curves, this needs a complete
overhaul". Also "we need to maintain volume and shape". Earlier the same day, on the Skull starter
with defaults and no symmetry: shards in the mouth and the nose socket.

Decision so far (owner, 2026-12-03): keep QuadriFlow (PRD D6) and rebuild the stages around it,
about 5 working days. A bespoke remesher (2 to 3 months to match QuadriFlow) is not pursued. A
custom cross field under QuadriFlow's flow and extraction (about 2 to 3 weeks more) is the
follow-up only if §6 shows the edge flow is still the weak point.

## 1. What is wrong (from the screenshots and the code)

| # | Seen | Where | Cause |
|---|---|---|---|
| F1 | Spikes and shards in the ears, the eye sockets, the mouth corner (Head) and the nose socket and mouth (Skull); the cranium and cheeks are clean | `reproject.cpp` | Each level vertex casts a ray along its normal from its smoothed position and takes the **nearest hit on either side** (the bake's "Closest", ADR-016). Inside a fold (ear rim, eyelid, lip corner, nasal wall) the nearest hit is often the fold's far side, so neighbouring vertices land on opposite sides. Nothing limits an offset's length or checks that it agrees with its neighbours. |
| F2 | An ear is a handful of quads | `RemeshOptions::adaptiveDensity` off by default; Remesh dialog | One quad size everywhere (20 000 quads over the whole bust). Detail smaller than a quad cannot be in the cage, so the levels above must carry it all, through F1. |
| F3 | The cage sits inside the surface | QuadriFlow output, then Catmull-Clark | QuadriFlow's vertices are on the surface and its faces are chords; Catmull-Clark's limit surface lies inside its cage. The base level loses volume on rounded shapes, and every level's offsets are larger than they need be, which makes F1 likelier. |
| F4 | With guide curves: wobbly patches of singularities over the cheeks, the neck and the chest; a jagged bottom border | `quad_remesh.cpp` constraints, `guide_field.h` | The constraints are hard on a half-quad band and carried up QuadriFlow's whole hierarchy (ADR-026), where one coarse vertex stands for a wide area and many curve directions. They fight the field instead of steering it, and the guide density raises the scale abruptly. To be measured in R1 before it is fixed. |
| F5 | Detail lost before QuadriFlow sees the mesh | `remesh.cpp` steps 2 (Catmull-Clark smoothing of a coarse source, decimation of a dense one) | Smoothing rounds small features off; the decimation does not weight curvature. Measured in R1; changed only if R1 shows it matters. |
| F6 | None of this was caught before the hand test, twice | `tests/remesh/` | The tests use generated shapes (a sphere head, a scan, the tutorial head) and check quad share, manifoldness, folds and the PRD's 0.2 % on one synthetic mesh. No test remeshes the starters, and none counts spikes or measures volume. |
| F7 | Shards along thin walls, socket rims and tooth edges (Skull) | `remesh.cpp` `untangleFolds` | Measured 2026-12-03: it took every edge sharper than 90 degrees as a knot, though thin walls are that sharp in the source too, relaxed them and snapped them to the nearest surface, often the wall's other side. With it off, the Skull's top-level flipped faces fell from 17 145 to 1 507. |
| F8 | Teeth missing or blobs (Skull) | QuadriFlow per model | One quad size for the whole model: a tooth's share of 20 000 quads is 17 to 46, and QuadriFlow gives a piece that small no faces or a blob (4 of 30 pieces lost). |

Work in progress folded in (uncommitted, 2026-12-03, Skull with two levels, defaults): each piece
remeshed on its own with at least 200 quads (retried larger if it comes out short, kept as its
own triangles if QuadriFlow cannot do it); reprojection per piece, taking a hit that faces the
sample's way (`facingHit`); `untangleFolds` counting a fold only where the source does not fold
as much, and keeping a round only if it untangles. Top level: flipped faces 7 766 to 625, the
largest source-to-new distance 5.35 % to 1.66 % of the diagonal, all 30 pieces kept; the inside of
the nasal cavity is still ragged (walls thinner than a quad: R4's thinness density). Open: an
Eigen range assertion inside QuadriFlow on the whole plain Skull at 5 000 quads, and 6 open edges
on the cranium at 8 000. It is not committed on its own; R2 starts from it.

## 2. Targets: what "maintains volume and shape" means

Measured by R1's quality tool on each starter of §3, at the dialog's defaults, at the top
reprojected level unless said otherwise. The figures are proposals for the owner (§7).

| Measure | Target | Note |
|---|---|---|
| Distance, both ways: new to old and old to new | max < **0.2 %** of the bounds' diagonal | PRD M5 "reprojected detail differs from source by < 0.2 % bbox diagonal", today checked on one synthetic mesh only. Both ways, so a lost ear counts as well as a spike. |
| Volume | change < **0.5 %** | Closed starters. Open ones (the busts' cut bottom) are closed with a flat cap for the measure only. |
| Spikes | **0** | A level vertex whose offset is longer than 4 times its local edge length, or an edge whose two faces meet at more than 150 degrees where the source has no such crease. |
| Folds and flipped faces | **0** | As `remesh_head_test.cpp` counts them, on every level. |
| Base level alone | volume change < **2 %**, max distance < 1 % | The cage: QuadriFlow's chords and Catmull-Clark's shrinkage, after R3's fit. |
| Quads, manifold | ≥ 98 % quads, no non-manifold edges | PRD M5, unchanged. |
| With guide curves | singularities at most 10 % more than without; mean edge angle to the curves ≤ 10 degrees (`measureGuideAlignment`) | Guides must not make the mesh worse than no guides. |
| Speed | the 2 M-triangle bench still under 30 s | PRD M5. New reprojection and cage fit: at most 3 s together. |

## 3. Test set

The starters with the features that break: **Head, Head (Stylised), Skull, Planar Head, Hand,
Foot, Female Body, Rabbit, Bear** (ears, eye sockets, lips, nostrils, fingers, a multi-piece
model, open borders). Each at the dialog defaults, with adaptive density, and with symmetry. Head
and Skull also with a fixed set of guide curves made by the tool, so they are the same every run:
loops around the eyes and the mouth (the surface cut by spheres at fixed points) and a line down
the centre.

## 4. Build plan, one phase of six slices

| Slice | What | Main files | Estimate |
|---|---|---|---|
| R1 | **Quality tool first, before any fix.** `cumadh_remesh_quality` (headless): remeshes the §3 set, prints §2's measures per case, writes pictures (shaded and wire close-ups of the ears, the eyes, the nose and the mouth, rendered on the CPU as `tools/brush_thumbnails` shades its patches), and exits non-zero past a target. Records today's numbers as the baseline, F4's and F5's causes measured. A Catch2 case runs Head and Skull at a small target in the ordinary suite; the full set is label `bench`, as `cumadh_remesh_bench` is. | new `tests/bench/remesh_quality.cpp`, `tests/remesh/remesh_starters_test.cpp` | 1 d |
| R2 | **Reprojection that cannot cross a fold.** Each level vertex looks for the old surface only near where its parents found it (the source points carried down the levels, the search limited to a sphere around them), takes a hit that faces its way (`facingHit`, from the work in progress), and falls back to the nearest point in that same neighbourhood, not anywhere. A spike guard after each level: an offset far longer than its local edge length, or far from its neighbours' average, is replaced by the neighbours' smoothed offset and counted. Per-piece sources (work in progress) kept. ADR-024 amendment. | `reproject.{h,cpp}`, `mesh_pieces.*` | 1.5 d |
| R3 | **Cage fit.** After QuadriFlow and cleanup, the base vertices are moved so that the base's Catmull-Clark limit surface lies on the old surface (a few damped iterations: limit position, nearest old point, move by the difference; a move that would fold a face is undone). Then F5, if R1 showed it matters: the decimation weighted by curvature, the pre-smoothing kept to what the target needs. | new `cage_fit.{h,cpp}`, `remesh.cpp`, `decimate.cpp` | 0.5 d |
| R4 | **Density where the detail is, on by default.** The wanted density from curvature (today's) plus thinness (the distance through the surface along the inward normal, so an ear rim or a lip gets small quads), the ratio capped (proposal: quads at most 8 times smaller in area than the average). "Adaptive density" checked by default in the dialog; the target count still sets the total. | `remesh.cpp` density, `remesh_dialog.cpp`, `remesh_options.h` | 0.5 d |
| R5 | **Guide curves that steer.** From R1's measurement of F4: constraints on the finest levels only, eased in by weight instead of hard on a band; the curves resampled and smoothed before use; where two curves cross at an angle far from 90 degrees, the weaker one gives way there; the guide density eased over two quads instead of stepped. Must meet §2's guide row on Head and Skull. ADR-026 amendment. | `quad_remesh.cpp`, `guide_field.{h,cpp}`, `remesh.cpp` | 1 d |
| R6 | **Wrap-up.** `--smoke-remesh` pictures of the Head and Skull close-ups; the user guide's remesh page (adaptive density now on by default, what the guides do); ADR-024 and ADR-026 amendments; STATUS.md with R1's before and after table; the 2 M bench once in release. | `docs/user/*`, `docs/ARCHITECTURE.md`, `docs/STATUS.md` | 0.5 d |

About 5 working days, two sessions. Then one gate: build, the `[remesh]` tests and the quality
tool's full set, one fresh-context review of R2 and R3 (they move every remeshed vertex), the
owner's look at the before and after pictures, then the full suite when the owner asks, and a
new MSI for the hand test.

## 5. Risks

- **R2's limited search can miss a feature the cage does not reach** (a long thin horn far from
  any base vertex). Mitigated by R4 (small quads there) and R3 (the cage closer to the surface);
  the old surface-wide nearest point stays as the last fallback, counted, and the quality tool
  reports the count per case.
- **The spike guard can flatten a real sharp detail** (a horn tip). The guard compares with the
  source: an offset is a spike only if the source has no matching crease there.
- **Adaptive density on by default changes every remesh's output**, not only the bad ones.
  Old files are unaffected (a remesh is a one-off command), but tutorials or screenshots of a
  remeshed mesh may need redoing.
- **Guide curves are research-grade** (PRD §9 risk table). If R5 cannot meet the guide row, the
  fallback is that guides only steer and do not raise density, and the custom cross field
  becomes the follow-up.
- **Time on the 2 M bench**: R2's carried correspondence should be cheaper than today's global
  rays; R3 costs a few BVH queries per base vertex. Both are measured in R6.

## 6. After this phase

The owner hand-tests the Head, with and without guides, and the Skull. If shape and volume hold
but the edge flow is still not good enough, the next step is the custom cross field (curvature
aligned, guides as true constraints, symmetry built in) feeding QuadriFlow's flow and extraction:
about 2 to 3 weeks, its own spec.

## 7. Questions for the owner

1. The targets in §2: max distance 0.2 % of the diagonal (the PRD's), volume 0.5 %, the base
   level 2 %, zero spikes, the guide row. Keep, tighten or loosen?
2. Adaptive density on by default (R4)?
3. The plan in §4 as one phase, stopping after R6 for your hand test?
