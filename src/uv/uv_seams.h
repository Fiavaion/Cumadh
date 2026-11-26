#pragma once

// Painted seams to edges (PRD M5 "seam painting"; ADR-025).
//
// The seam mask (UvControls::seams) is painted with a brush, so a stroke marks a band of
// vertices a few edges wide, not a line of edges. Forcing every edge inside the band into
// the cut would chop it into slivers. Instead each connected painted stroke becomes one
// path of edges: the shortest path, along edges between painted vertices, joining the two
// painted vertices farthest apart (by that same path length). A straight or curved stroke
// becomes its centre line; a stroke that closes on itself (a ring) becomes the longer half
// of it, so paint a closed loop as two strokes, each its own path.

#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"

#include <cstdint>
#include <span>
#include <vector>

namespace cumadh::uv {

// A vertex counts as painted at or above this mask value.
inline constexpr float kSeamPainted = 0.5f;

// The seam edges the mask marks on `mesh` (whose adjacency is `adjacency`): one path per
// connected group of painted vertices, as above. Edges are {v0 < v1}, sorted. A mask that
// does not have one value per vertex marks nothing.
std::vector<Edge> seamPaths(const Mesh& mesh, const Adjacency& adjacency, std::span<const float> mask);

// A key for an undirected edge, for sets of edges.
inline uint64_t edgeKey(uint32_t a, uint32_t b) {
    return a < b ? (uint64_t{a} << 32) | b : (uint64_t{b} << 32) | a;
}

} // namespace cumadh::uv
