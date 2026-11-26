#pragma once

// The nearest point of a mesh's surface to a point (ADR-024): what the remesher samples the
// source's freeze mask at, falls back to where a ray along the normal finds no surface, and
// measures a remesh's deviation from its source with (PRD M5 "Reprojected detail after
// remesh differs from source by < 0.2 % bbox diagonal").
//
// Searches the BVH of level 0 of `mesh` (bake::buildSourceSurface builds it with small
// leaves), nearest boxes first, pruning boxes farther than the best point so far. Each
// polygon is its fan triangles (core/mesh/triangulate.h). Ties go to the lower face, then
// the earlier triangle, so the result does not depend on the traversal.

#include "core/bvh/level_bvh.h"
#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <array>
#include <cstdint>
#include <limits>

namespace cumadh::remesh {

struct ClosestPoint {
    bool found = false;
    Vec3 point;
    float distance = std::numeric_limits<float>::max();
    uint32_t face = 0;
    std::array<uint32_t, 3> triangle{}; // vertex indices of the fan triangle
    Vec3 barycentric;                   // weights of `triangle`'s vertices, summing to 1
};

// The nearest surface point of `mesh` (whose level-0 BVH is `bvh`) to `p`, within
// `maxDistance`; not found if the mesh has no face that close.
ClosestPoint closestPoint(const LevelBvh& bvh, const Mesh& mesh, Vec3 p,
                          float maxDistance = std::numeric_limits<float>::max());

// The nearest point of triangle (a, b, c) to p, as barycentric weights of a, b, c.
Vec3 closestOnTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c);

} // namespace cumadh::remesh
