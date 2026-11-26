#pragma once

// Quadric decimation (PRD M5 "Decimation (quadric) for export"; ADR-024 amendment "Pre-
// coarsening"). Cumadh extension, PRD M5: Mudbox's own export has no decimation, so no
// MUDBOX_PARITY section applies.
//
// Garland and Heckbert's quadric error metric ("Surface Simplification Using Quadric
// Error Metrics", 1997) with half-edge collapses: each step removes one vertex u by
// moving it onto a neighbour v, which stays where it is. The cost of u -> v is the mean
// squared distance from v's position to the planes of the triangles u's region has
// absorbed so far (every plane weighted by its triangle's area), so the cheapest
// collapses are the ones that change the surface least, and u's quadric is added to v's.
// Half-edge collapses keep a subset of the input's vertices, unmoved: per-vertex data
// (the freeze mask, or a sculpt layer's positions for a per-layer export) follows through
// `sourceVertex`, and a UV is never interpolated, only taken from the corner it came from.
//
// What is kept:
//   - Open borders, UV seams (edges whose two triangles' UVs differ at either end) and,
//     when asked, the frozen region's border (edges whose ends lie on either side of
//     freeze 0.5) are constrained chains: a vertex on one moves only along it, onto its
//     neighbour on the same chain, and planes through each such edge, perpendicular to
//     its triangle, hold the chain's shape. A vertex where chains of different kinds meet,
//     a chain ends or branches, or a chain turns by more than 45 degrees never moves.
//   - Manifoldness: a collapse is refused when the edge's two ends share neighbours other
//     than the vertices opposite it (the link condition), when it would make a triangle
//     that exists already, and at vertices that are not manifold to begin with (those
//     never move, and edges with more than two triangles are not touched).
//   - Orientation: a collapse is refused if it would turn any remaining triangle's normal
//     by more than about 78 degrees.
//
// The output is triangles (polygons are fan-triangulated first, as the viewport draws
// them). Collapses are taken in passes, cheapest first, none next to another in the same
// pass (decimate.cpp). Deterministic: the costs are computed in parallel, each vertex's
// alone, and every tie is broken by vertex index, so the thread count changes nothing.

#include "core/mesh/mesh.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace cumadh::remesh {

struct DecimateOptions {
    // Triangles wanted. 0: `ratio` of the input's triangles.
    uint64_t targetTriangles = 0;
    float ratio = 0.5f; // in (0, 1]
    // Stops early once the cheapest collapse left would move the surface by more than this
    // (world units, root mean square distance to the planes its vertex's region had);
    // 0: no limit.
    float maxError = 0.0f;
    // The border of the frozen region (Mesh::freeze, ADR-014) is kept as a chain.
    bool keepFreezeBorder = false;
    const std::atomic<bool>* cancel = nullptr; // read between collapses
};

struct DecimateResult {
    bool ok = false;
    bool cancelled = false;
    std::string error; // English
    // Triangles; one UV per corner if the input had UVs; the freeze mask if it had one.
    Mesh mesh;
    // Per output vertex, the input vertex it is (same position, same freeze value).
    std::vector<uint32_t> sourceVertex;
    uint64_t inputTriangles = 0;
    // The largest collapse cost taken, as a distance (see maxError).
    double largestError = 0.0;
    // Collapses that reached the target were stopped short because every vertex left was
    // kept by the rules above: the result has more triangles than asked for.
    bool stoppedByConstraints = false;
};

// How many triangles fan triangulation makes of `mesh`'s polygons.
uint64_t triangleCount(const Mesh& mesh);

// Decimates `input` (see above). Never throws: out-of-memory comes back as `error`.
DecimateResult decimate(const Mesh& input, const DecimateOptions& options);

} // namespace cumadh::remesh
