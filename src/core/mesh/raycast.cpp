#include "core/mesh/raycast.h"

#include "core/mesh/mesh.h"

#include <cmath>

namespace cre {
namespace {

// Möller-Trumbore ray-triangle intersection. Returns the ray distance to the hit, or
// a negative value for a miss (parallel, outside the triangle or behind the origin).
float intersectTriangle(const Ray& ray, Vec3 a, Vec3 b, Vec3 c) {
    constexpr float kParallel = 1e-12f;
    const Vec3 edge1 = b - a;
    const Vec3 edge2 = c - a;
    const Vec3 p = cross(ray.direction, edge2);
    const float determinant = dot(edge1, p);
    if (std::fabs(determinant) < kParallel) {
        return -1.0f;
    }
    const float inverse = 1.0f / determinant;
    const Vec3 toOrigin = ray.origin - a;
    const float u = dot(toOrigin, p) * inverse;
    if (u < 0.0f || u > 1.0f) {
        return -1.0f;
    }
    const Vec3 q = cross(toOrigin, edge1);
    const float v = dot(ray.direction, q) * inverse;
    if (v < 0.0f || u + v > 1.0f) {
        return -1.0f;
    }
    return dot(edge2, q) * inverse;
}

} // namespace

std::optional<RayHit> raycast(const Mesh& mesh, const Ray& ray) {
    std::optional<RayHit> nearest;
    for (uint32_t face = 0; face < mesh.faceCount(); ++face) {
        const std::span<const uint32_t> vertices = mesh.faceVertices(face);
        for (std::size_t i = 1; i + 1 < vertices.size(); ++i) { // triangle fan from corner 0
            const float t = intersectTriangle(ray, mesh.positions[vertices[0]], mesh.positions[vertices[i]],
                                              mesh.positions[vertices[i + 1]]);
            if (t > 0.0f && (!nearest || t < nearest->distance)) {
                nearest = RayHit{t, ray.origin + ray.direction * t, face};
            }
        }
    }
    return nearest;
}

} // namespace cre
