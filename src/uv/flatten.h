#pragma once

// Flattening one disk-shaped chart (Auto UV's "few seams" method, ADR-034): the UVs of a
// triangulated disk whose triangles each have a target shape, the shape the chart should
// give them (the 3D triangle laid flat, scaled by the texel density wanted there).
//
// It starts from least-squares conformal maps (LSCM, Levy et al. 2002), or a Tutte
// embedding where LSCM cannot be solved, and then minimises the as-rigid-as-possible energy
// (Liu et al. 2008, "A local/global approach to mesh parameterization"): each triangle as
// close as it can be to a rotation of its target.
// On request, from a start with no flipped triangle, each global step is taken only as far
// as keeps every triangle the right way round (the line search of Smith and Schaefer 2015,
// "Bijective parameterization with free boundaries"), so none ever flips. The boundary is
// free: the chart takes whatever outline its triangles want.
//
// The result's scale is its targets' (one target unit is one UV unit). Deterministic.

#include "core/math/vec.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cumadh::uv {

struct FlattenInput {
    uint32_t vertexCount = 0;
    std::vector<uint32_t> triangles;          // three chart vertices each, wound as the surface
    std::vector<std::array<Vec2, 3>> targets; // per triangle: its corners' target positions
};

struct Flattened {
    std::vector<Vec2> uvs;      // per chart vertex
    std::vector<float> areaLog; // per triangle: log of its UV area over its target's
                                // (both normalised by the chart's totals)
    double meanAreaLog = 0.0;   // target-area-weighted mean of |areaLog|
    uint32_t flipped = 0;       // triangles wound the wrong way (none from a flip-free start)
    double stretch = 0.0;       // L2 stretch against the targets (1: none)
    std::string error;          // English; empty on success
    bool ok() const { return error.empty(); }
};

// The target shape of a 3D triangle: its corners laid flat (corner 0 at the origin, edge 01
// along +u), scaled by `scale`.
std::array<Vec2, 3> flatTriangle(Vec3 p0, Vec3 p1, Vec3 p2, float scale);

// Fails (with `error`) unless the triangles form one disk: connected, manifold, one
// boundary loop. `iterations` local/global steps; `preventFlips` takes each only as far as
// keeps every triangle the right way round (slower: one nearly collapsed triangle holds
// every step back).
Flattened flatten(const FlattenInput& input, int iterations, bool preventFlips = false);

} // namespace cumadh::uv
