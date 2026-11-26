#pragma once

// The faces a paint dab can reach: every face of the level whose bounding box meets the
// dab's world sphere (ARCHITECTURE §3 "bvh.gather", for faces instead of vertices;
// ADR-019). A sculpt dab moves vertices, so LevelBvh::gather lists vertices; a paint
// dab colours the texels inside faces, which a face reaches even when none of its
// corners lies in the sphere (a large face under a small brush).
//
// The walk descends the level's BVH (core/bvh/level_bvh.h) through every node whose box
// meets the sphere, first child first, and lists the faces of each leaf reached in cell
// and face order, so the list is the same on every run.

#include "core/math/vec.h"

#include <cstdint>
#include <vector>

namespace cumadh {
struct Mesh;
class LevelBvh;
} // namespace cumadh

namespace cumadh::paint {

// Appends to `faces` every face of `level` (the mesh `bvh` was built for) whose box is
// within `radius` of `centre`.
void gatherFaces(const LevelBvh& bvh, const Mesh& level, Vec3 centre, float radius,
                 std::vector<uint32_t>& faces);

} // namespace cumadh::paint
