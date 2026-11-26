#pragma once

// Measurements of a UV layout, for the PRD M5 acceptance ("Auto UV of test head: zero
// overlapping charts, stretch metric within xatlas defaults, symmetric halves mirrored when
// symmetry is on"), the tests and `cumadh --smoke-uv` (ADR-025). They read UVs only through
// a mesh's per-corner UVs, as the renderer, paint and bake do, fan-triangulating each face
// as they do.

#include "core/math/vec.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"
#include "uv/uv_symmetry.h"

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace cumadh::uv {

struct OverlapReport {
    uint64_t triangles = 0;
    uint64_t overlappingPairs = 0; // UV triangles whose insides overlap in one tile
    uint64_t crossingTiles = 0;    // triangles not inside one UDIM tile
    uint64_t degenerate = 0;       // zero-area UV triangles (not tested)
};

// Every pair of UV triangles (both faces' fans) is tested, per tile, by the separating
// axis theorem on the triangles shrunk by a hundred-thousandth towards their centroids,
// so triangles that only share an edge or a corner (neighbours in a chart, charts that
// touch) do not count, and any real overlap (a fold, two charts on one another) does.
OverlapReport findOverlaps(const Mesh& mesh);

struct Stretch {
    double l2 = 0.0;   // area-weighted RMS stretch, 1 = the surface's shape kept exactly
    double linf = 0.0; // the worst triangle's largest stretch
    // The triangles' largest stretch at the 99th percentile of surface area: the worst stretch
    // over all but 1 % of the surface. Unlike linf it does not swing with one sliver triangle
    // (xatlas's charts differ in such slivers between standard libraries).
    double p99 = 0.0;
    uint64_t degenerate = 0; // triangles with zero UV area and non-zero surface area
};

// Sander, Snyder, Gortler, Hoppe (2001) texture stretch, normalised by the layout's total
// UV area over the total surface area, so a uniform scale measures 1. Triangle soups: three
// positions and three UVs per triangle.
Stretch measureStretch(std::span<const Vec3> positions, std::span<const Vec2> uvs);
// The same over a mesh's faces (fan triangles).
Stretch measureStretch(const Mesh& mesh);

// UV charts (islands): faces joined where they share a vertex with the same UV, as
// xatlas's packer joins them (so two pieces touching at one corner are one chart). Per
// face, a chart number from 0; `count` gets the number of charts.
std::vector<uint32_t> uvCharts(const Mesh& mesh, const Adjacency& adjacency, uint32_t* count = nullptr);

// The smallest distance, in texels at `resolution`, between UV triangles of different
// charts in the same tile; `cutoff` (texels) or more is reported as `cutoff`.
double minChartGap(const Mesh& mesh, std::span<const uint32_t> faceChart, int resolution, double cutoff);

// Interior edges whose UVs differ on their two faces (the layout's seams), {v0 < v1}.
std::vector<Edge> uvSeamEdges(const Mesh& mesh, const Adjacency& adjacency);

// The largest |uv(f, k - j) - mirror(uv(source, j))| over the mirrored faces, mirror being
// u -> 2 floor(u) + 1 - u (reflection about the tile's vertical centre line).
double mirrorError(const Mesh& mesh, const MirrorHalves& halves);

} // namespace cumadh::uv
