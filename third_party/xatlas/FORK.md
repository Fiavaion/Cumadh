# Cumadh's fork of xatlas

A light fork, allowed by ADR-025 only because Auto UV needs two things stock xatlas has no
input for. Every change is marked `Cumadh fork` in `xatlas.h` / `xatlas.cpp`. Nothing else in
xatlas is changed: its chart metrics, parameterisation (LSCM, piecewise fallback) and packer
are used as they are.

## Why

1. **Polygons must not be split between charts.** Cumadh meshes are polygon meshes (quads above
   all) with one UV per face corner. xatlas triangulates polygons and grows charts triangle
   by triangle, so a quad's two triangles can end up in different charts, which a per-corner
   UV of one quad cannot express.
2. **Per-edge weights.** PRD M5 asks for protect / attract painting (keep seams away from, or
   draw them to, painted areas) and seam painting (user seams forced into the cut). Stock
   xatlas has only global weights (`ChartOptions`) and no way to forbid a seam crossing.

## The changes

- `MeshDecl::facePolygonData` (triangle input only): triangles with the same polygon id that
  share an edge always join the same *planar region*. xatlas already grows charts by planar
  region (a region is added to a chart whole), so a polygon is never split by chart growing,
  filling holes or merging. A region holding a non-planar polygon is not turned into a planar
  chart (it is grown like any other face).
- `MeshDecl::edgeCostData` (triangle input only, one float per triangle edge): added to the
  cost of growing a chart across an edge, as the length-weighted mean over the edges between
  the candidate region and the chart (like xatlas's seam metrics). Positive costs attract
  chart boundaries, negative ones keep them away. A cost >= `kForcedSeamCost` is a forced
  seam: growing across it costs `FLT_MAX`, regions never span it, and two charts sharing one
  are never merged.
- The internal `Mesh` stores both per face / per edge (flags `HasPolygons`, `HasEdgeCosts`),
  and `ChartGroup::createMesh` copies them into each chart group's mesh.

- `XA_ASSERT`'s warning names `xatlas.cpp` instead of `__FILE__`, which put the build
  machine's absolute path into every release binary (release gate 2026-12-08, TD-098).

Not covered by the fork: xatlas's piecewise fallback (charts whose LSCM parameterisation is
invalid are re-grown triangle by triangle) can still split a polygon. Cumadh detects and repairs
that case after unwrapping (`src/uv/unwrap.cpp`, counted in `UnwrapResult::repairedFaces`).
