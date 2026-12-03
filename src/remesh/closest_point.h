#pragma once

// The nearest point of a mesh's surface to a point (ADR-024): what the remesher samples the
// source's freeze mask at, falls back to where nothing nearer is found, and measures a
// remesh's deviation from its source with (PRD M5 "Reprojected detail after remesh differs
// from source by < 0.2 % bbox diagonal"); and the same, and a ray's hit, limited to a
// neighbourhood of the surface (SurfaceRegion), which reprojection searches.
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

// A neighbourhood of a surface (reproject.h, "Where a level vertex looks"): the part of it
// inside a sphere, on triangles whose geometric normal does not point against `facing`.
// Across a thin wall or a fold the far side is often inside the sphere too, but turned
// away; the facing test leaves it out.
struct SurfaceRegion {
    Vec3 centre;
    float radius = 0.0f;
    Vec3 facing; // any length; zero: every triangle faces the right way
};

// Where the segment from origin - reach * direction to origin + reach * direction (direction
// of unit length) first crosses `region` of `mesh`'s surface, nearest `origin` (both sides
// of a triangle count; the hit point must lie inside the sphere). `distance` is how far the
// hit is from `origin`. Not found when the segment crosses no triangle of the region.
ClosestPoint regionHit(const LevelBvh& bvh, const Mesh& mesh, Vec3 origin, Vec3 direction, float reach,
                       const SurfaceRegion& region);

// The nearest point to `p` of `region` of `mesh`'s surface. Per triangle the nearest point
// to `p` is taken when it lies inside the sphere, else the triangle's nearest point to the
// sphere's centre when that does; not found when no triangle of the region reaches the
// sphere.
ClosestPoint regionClosest(const LevelBvh& bvh, const Mesh& mesh, Vec3 p, const SurfaceRegion& region);

} // namespace cumadh::remesh
