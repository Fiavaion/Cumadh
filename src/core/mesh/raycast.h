#pragma once

// Ray-triangle intersection and the hit record of a ray cast into a mesh (MUDBOX_PARITY
// §2 "Tumble on object"; ARCHITECTURE §3 `bvh.raycast` for brush dabs).
//
// Meshes are searched through their BVH (core/bvh/level_bvh.h); this file holds the one
// primitive every search uses, so a brute-force reference in the tests computes the
// very same numbers.

#include "core/math/ray.h"
#include "core/math/vec.h"

#include <array>
#include <cstdint>

namespace cumadh {

// The nearest hit of a ray on a polygon mesh. Polygons are fan-triangulated from
// their first corner, as for display (core/mesh/triangulate.h).
struct RayHit {
    float distance = 0.0f; // along the ray, in units of ray.direction
    Vec3 point;            // ray.origin + ray.direction * distance
    uint32_t face = 0;     // the polygon hit
    // The fan triangle hit, as vertex indices of the mesh, and the hit point's
    // barycentric weights for those three vertices (they sum to 1).
    std::array<uint32_t, 3> triangle{};
    Vec3 barycentric;
};

// One ray-triangle test (Möller-Trumbore). Both sides of the triangle count as surface.
struct TriangleHit {
    float distance = -1.0f; // negative: no hit in front of the origin
    float u = 0.0f;         // barycentric weight of b
    float v = 0.0f;         // barycentric weight of c (a gets 1 - u - v)
};
TriangleHit intersectTriangle(const Ray& ray, Vec3 a, Vec3 b, Vec3 c);

} // namespace cumadh
