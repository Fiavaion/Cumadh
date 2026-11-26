#pragma once

// The unique edges of a mesh, without building full adjacency.

#include "core/mesh/adjacency.h"

#include <vector>

namespace cumadh {

struct Mesh;

// Every polygon edge exactly once, as Edge{v0 < v1}, sorted by (v0, v1). Degenerate
// corner pairs (the same vertex twice in a row) are skipped. This is the same edge set
// as buildAdjacency(mesh).edges but much cheaper: it needs only 4 bytes per face corner
// of scratch memory and no global sort, which matters for the wireframe of a 20 M-face
// mesh. Two Edge values are laid out like a GPU line list (two uint32 indices each).
std::vector<Edge> uniqueEdges(const Mesh& mesh);

} // namespace cumadh
