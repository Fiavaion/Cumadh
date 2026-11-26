#include "core/mesh/raycast.h"

#include <cmath>

namespace cumadh {

// Möller-Trumbore. A miss (parallel, outside the triangle or behind the origin) returns
// a negative distance.
TriangleHit intersectTriangle(const Ray& ray, Vec3 a, Vec3 b, Vec3 c) {
    constexpr float kParallel = 1e-12f;
    const Vec3 edge1 = b - a;
    const Vec3 edge2 = c - a;
    const Vec3 p = cross(ray.direction, edge2);
    const float determinant = dot(edge1, p);
    if (std::fabs(determinant) < kParallel) {
        return {};
    }
    const float inverse = 1.0f / determinant;
    const Vec3 toOrigin = ray.origin - a;
    const float u = dot(toOrigin, p) * inverse;
    if (u < 0.0f || u > 1.0f) {
        return {};
    }
    const Vec3 q = cross(toOrigin, edge1);
    const float v = dot(ray.direction, q) * inverse;
    if (v < 0.0f || u + v > 1.0f) {
        return {};
    }
    return {dot(edge2, q) * inverse, u, v};
}

} // namespace cumadh
