#pragma once

// Adaptive density (RemeshOptions::adaptiveDensity, on by default; ADR-024, amended by the
// remesh rework's R4, docs/design/remesh-rework.md F2): the relative density of quads wanted
// at each vertex of the triangles QuadriFlow solves on (QuadRemeshInput::density), so the
// detail gets small quads and flat, open parts larger ones, the target count still setting the
// total (quad_remesh.cpp normalises it). Internal to cumadh_remesh.
//
// Two causes, the larger of the two wins at a vertex:
//   - curvature: the relative curvature (core/mesh/freeze_mask.h, a sphere reads about 1)
//     smoothed over about a quad's width, taken relative to its mean: density 1 + that, at
//     most 5 (ADR-024's original adaptive density);
//   - thinness: how far the surface is through, along the inward normal, or across a narrow
//     gap to the surface facing it, along the outward normal (surfaceThickness, a
//     shape-diameter-style measure from a few rays). Where a wall or a gap is narrower than
//     two target quad sides (an ear's rim, a lip and the mouth's slit, a nasal wall, an
//     eyelid's corner, a finger, the cleft between toes, a tooth's edge) the density asks for
//     quads half as wide as it: (2 side / thickness)^2. Without it a quad spans both sides,
//     and the levels above must carry the whole wall (F2), through folds.
// The larger is smoothed over about a quad's width, then capped: no vertex asks for more than
// kMaxDensityRatio times the surface's area-weighted mean (quads at most 8 times smaller in
// area than the average), so a few thin spots cannot take the quads from everywhere else.

#include "core/mesh/mesh.h"

#include <cstdint>
#include <vector>

namespace cumadh::remesh {

inline constexpr float kMaxDensityRatio = 8.0f;

// Per vertex of `tri` (every face a triangle), the smaller of two medians, each over a cone
// of rays (remesh_density.cpp) to the first surface they meet: about the inward normal (the
// distance through) and about the outward normal (the gap to a facing surface); at most
// `maxDistance`, also for a ray that meets nothing. Parallel; the same values for any thread
// count.
std::vector<float> surfaceThickness(const Mesh& tri, float maxDistance);

// The density described above for `tri` remeshed to `targetFaces` quads.
std::vector<float> adaptiveDensity(const Mesh& tri, uint32_t targetFaces);

} // namespace cumadh::remesh
