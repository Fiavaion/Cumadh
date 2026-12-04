# QuadriFlow in Cumadh

The quad remesher behind `src/remesh` (PRD D6, PRD M5, ADR-024), built as the static library
`cumadh_quadriflow` by this folder's `CMakeLists.txt` (Cumadh's own) and included by
`src/remesh/quad_remesh.cpp` only.

## What is here and where it comes from

| Path | Origin | Licence |
|---|---|---|
| `src/` | [hjwdzh/QuadriFlow](https://github.com/hjwdzh/QuadriFlow) at `810b7a0967c35b0dc85b4464e3835e26a756c967` (2019-12-07), the files the remesher needs (not `main.cpp`, `loader.*`, `localsat.*`, `post-solver.cpp`, `Optimizer.cu`), with Cumadh's changes below | BSD-3-Clause with the LBNL "Enhancements" paragraph (SPDX `BSD-3-Clause-LBNL`), `LICENSE.txt` |
| `3rd/lemon-1.3.1/` | LEMON 1.3.1 as QuadriFlow bundles it: the 22 headers its graphs and flow algorithms need, header-only (`LEMON_ONLY_TEMPLATES`) | Boost Software License 1.0, `3rd/lemon-1.3.1/LICENSE` |
| `3rd/lemon-1.3.1/lemon/config.h` | written for Cumadh in place of the file LEMON's CMake generates | as LEMON |
| `3rd/pcg32/pcg32/pcg32.h` | as QuadriFlow bundles it (Wenzel Jakob's tiny PCG32) | Apache-2.0 (in the file) |
| `3rd/boykov_kolmogorov/` | Blender's `extern/quadriflow/patches/boykov_kolmogorov_max_flow.hpp`: Boost.Graph's Boykov-Kolmogorov max flow on plain arrays | MIT, `3rd/boykov_kolmogorov/LICENSE` |

Upstream's own `LICENSE.txt` is BSD-3-Clause plus a paragraph granting the authors a
licence to enhancements published without another licence; `docs/RESEARCH.md` listed
QuadriFlow as Apache-2.0 and Blender's `README.blender` says MIT: both are wrong about the
upstream file, which is what applies. Its solver needs Eigen (vcpkg port `eigen3`, MPL-2.0,
built with `EIGEN_MPL2_ONLY`). Upstream also used Boost.Graph and an external `minisat`
program; neither is used here.

## Cumadh's changes

`patches/cumadh.patch` is every change against upstream, generated from the files (apply it to
the upstream files listed above to get these). In short:

- **No Boost.** `flow.hpp`'s Boykov-Kolmogorov helper runs the algorithm from
  `3rd/boykov_kolmogorov` and grows its arrays as arcs come (upstream's caller adds more arcs
  than it announces). LEMON's push-relabel `Preflow` was tried first and rejected: a maximum
  flow is not unique, and QuadriFlow's quads depend on the short augmenting paths
  Boykov-Kolmogorov finds (Preflow gave 4 422 quads for a 20 000 target).
- **The flow is solved in two steps** (`Optimizer::optimize_integer_constraints`): first on
  the region within 16 arcs of an unbalanced equation, then, if that did not carry the whole
  supply, on the whole graph from the residual capacities the first step left. The result is
  a maximum flow of the whole graph. On the 2 M-triangle benchmark the first step carries 387
  of 588 units in 0.06 s, and the solve as a whole went from about 13 s to about 11 s (the
  second step's Boykov-Kolmogorov still grows its trees over the whole graph for the far
  units; Dinic and a widening cascade of regions were slower, `docs/STATUS.md` M5 slice 1).
- **`SimplicialLLT` under `EIGEN_MPL2_ONLY`.** Upstream fell back to `SparseLU` there because
  Eigen's simplicial Cholesky was LGPL; since Eigen 3.4 it is MPL-2.0. `SparseLU` took a second
  per solve of the final position pass (ten solves).
- **No `exit()`.** Every fatal path throws `std::runtime_error("QuadriFlow: ...")`, which
  `quad_remesh.cpp` turns into an error message; a dead debug block that wrote an OBJ to the
  author's desktop and exited is removed.
- **No SAT pass.** `Hierarchy::FixFlipSat` ran an external `minisat` through `system()` and
  temporary files; it ran only with `flag_aggresive_sat`, which Cumadh never sets. Removed, with
  `localsat.*`.
- **No file loading.** `Parametrizer::Load` (and `loader.cpp`) are removed; Cumadh passes meshes
  in memory.
- **pcg32 instead of `rand()`** for the initial random field: `RAND_MAX` differs between
  platforms, and `rand()` is global state.
- **Split vertices remember their parents** (`subdivide(..., parents)`,
  `Parametrizer::split_parents`), so per-vertex data (feature edges, constraints, densities)
  follows Initialize's edge splitting; and the split vertex's density is the mean of both
  ends (upstream's `0.5f * (rho[v0], rho[v1])` kept `rho[v1]` only).
- **Degenerate surfaces end with an error.** `Parametrizer::Initialize` throws when the target
  edge length is 0 (a surface with no area: every vertex on one line or at one point), and
  `subdivide(..., maxSplits)` throws past 64 x (area / target length^2 + input triangles)
  splits, about 24 times what Cumadh's test inputs need. Upstream split edges until memory ran
  out (8 GB in ten minutes on a collinear mesh, M5 review 2026-10-09), and Cumadh's Cancel, checked
  between steps, could not stop it. `src/remesh/remesh.cpp` refuses an area-less surface first.
- **`TravelField` ends a stuck walk.** `EstimateSlope` (adaptive scale) walks one target edge
  length across the faces from each face; a walk that has crossed `kMaxTravelFieldSteps` (4 096)
  faces ends where it is, as at a border. Upstream walked on: on the Skull starter's cranium with
  guide curves a walk made steps of no length at a vertex and its list of normals grew for
  170 s until `std::bad_alloc` (rework R6).
- **The integer solve can run again.** `ComputeIndexMap` is its two halves,
  `ComputeIndexMapFlow` (the edge values, the integer constraints and the flow, before anything
  changes the mesh; it clears what it fills first) and `ComputeIndexMapExtract`; the first
  returns `LatticeQuads()`, the quads its lattice covers (each face's signed area), which the
  extraction makes within about 0.5 %. `src/remesh/quad_remesh.cpp` solves the position field
  and the flow again at other scales and extracts the one nearest the face count wanted: the
  flow pairs up the position field's singularities, and the quads it makes went from 78 to
  98 % of the ask between asks a few hundred quads apart (2026-12-04, the Hand starter).
- **A target scale per vertex** (`Hierarchy::mTargetScale`) as the data term of
  `optimize_scale`'s adaptive mode (upstream: 1 everywhere), for adaptive density.
- **LEMON under C++20:** `std::allocator::construct`/`destroy` (removed in C++20) became
  `std::allocator_traits` calls in `bits/array_map.h`.
- `flow.hpp` includes `<cassert>` (Boost's headers used to bring it).

## Updating

Fetch the new upstream, apply `patches/cumadh.patch` (resolve what no longer applies), copy the
same file list here, regenerate the patch from the result, and rerun the `[remesh]` tests and
`cumadh_remesh_bench` (release) before and after: the same input, options and seed give the
same mesh, so a change of output is a change of behaviour.
