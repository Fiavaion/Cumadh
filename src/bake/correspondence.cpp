#include "bake/correspondence.h"

#include "core/bvh/base_bvh.h"
#include "core/multires/subdivision.h"
#include "core/multires/tangent_frame.h"

#include <algorithm>
#include <cmath>
#include <optional>

namespace cumadh::bake {

namespace {

// Leaves of a few faces: the bake casts millions of rays, so a leaf should hold little.
constexpr uint32_t kBakeLeafFaces = 8;

SourcePoint pointOnTriangle(const SourceSurface& source, const uint32_t v[3], Vec3 bary) {
    const Mesh& mesh = *source.mesh;
    const float w[3] = {bary.x, bary.y, bary.z};
    SourcePoint out;
    out.hit = true;
    Vec3 normal{};
    for (int i = 0; i < 3; ++i) {
        out.position += mesh.positions[v[i]] * w[i];
        normal += source.normals[v[i]] * w[i];
    }
    out.normal = normalize(normal);
    out.faceNormal = normalize(
        cross(mesh.positions[v[1]] - mesh.positions[v[0]], mesh.positions[v[2]] - mesh.positions[v[0]]));
    if (out.faceNormal == Vec3{}) {
        out.faceNormal = out.normal;
    }
    return out;
}

} // namespace

bool buildSourceSurface(const Mesh& source, bool withBvh, SourceSurface& out, std::string& error) {
    if (!cornersInRange(source)) {
        error = "the source mesh has a face corner out of range";
        return false;
    }
    out.mesh = &source;
    out.normals = angleWeightedNormals(source);
    out.bounds = boundsOf(source.positions);
    out.bvh = nullptr;
    if (withBvh) {
        auto base = std::make_shared<const BaseBvh>(source);
        out.bvh = LevelBvh::build(base, source, source, 0, kBakeLeafFaces);
        if (!out.bvh) {
            error = "could not build the source mesh's BVH";
            return false;
        }
    }
    return true;
}

bool sharesTopology(const TargetSurface& target, const Mesh& source) {
    return target.mesh.faces == source.faces && target.mesh.corners == source.corners &&
           target.mesh.vertexCount() == source.vertexCount();
}

SourcePoint correspondBySubdivision(const TargetSurface& target, const SourceSurface& source,
                                    const TargetSample& sample) {
    const std::size_t base = std::size_t{sample.triangle} * 3;
    const uint32_t v[3] = {target.mesh.corners[target.triangles.corners[base]],
                           target.mesh.corners[target.triangles.corners[base + 1]],
                           target.mesh.corners[target.triangles.corners[base + 2]]};
    return pointOnTriangle(source, v, sample.bary);
}

namespace {

// The hit `choice` picks on the segment [p - d n, p + d n], if any.
std::optional<RayHit> search(const SourceSurface& source, Vec3 p, Vec3 n, float d, SampleChoice choice) {
    const Mesh& mesh = *source.mesh;
    const auto cast = [&](Vec3 origin, Vec3 direction, float reach) -> std::optional<RayHit> {
        std::optional<RayHit> hit = source.bvh->raycast(mesh, Ray{origin, direction});
        if (hit && hit->distance > reach) {
            hit.reset();
        }
        return hit;
    };
    switch (choice) {
    case SampleChoice::FurthestOutside: return cast(p + n * d, -n, 2.0f * d);
    case SampleChoice::FurthestInside: return cast(p - n * d, n, 2.0f * d);
    case SampleChoice::Closest: break;
    }
    // Both rays start a hair behind p, so a source lying exactly on the target is found.
    const float eps = std::max(d * 1e-4f, 1e-7f);
    const std::optional<RayHit> outward = cast(p - n * eps, n, d + eps);
    const std::optional<RayHit> inward = cast(p + n * eps, -n, d + eps);
    if (outward && (!inward || std::fabs(outward->distance - eps) <= std::fabs(inward->distance - eps))) {
        return outward;
    }
    return inward;
}

} // namespace

SourcePoint correspondByRay(const SourceSurface& source, const TargetSample& sample, float searchDistance,
                            SampleChoice choice) {
    const Vec3 n = normalize(sample.frame.normal);
    if (n == Vec3{} || !source.bvh) {
        return {};
    }
    std::optional<RayHit> chosen = search(source, sample.position, n, searchDistance, choice);
    if (!chosen) {
        // A ray through a source vertex or edge can slip between its triangles (each
        // rejects it by a rounding error). Try once more, tilted by 1e-4 radians.
        const Vec3 tilted = normalize(n + anyPerpendicular(n) * 1e-4f);
        chosen = search(source, sample.position, tilted, searchDistance, choice);
    }
    if (!chosen) {
        return {};
    }
    const uint32_t v[3] = {chosen->triangle[0], chosen->triangle[1], chosen->triangle[2]};
    return pointOnTriangle(source, v, chosen->barycentric);
}

float bestGuessSearchDistance(const Aabb& target, const Aabb& source) {
    const Vec3 low = target.min - source.min;
    const Vec3 high = source.max - target.max;
    const float largest = std::max({std::fabs(low.x), std::fabs(low.y), std::fabs(low.z), std::fabs(high.x),
                                    std::fabs(high.y), std::fabs(high.z)});
    return std::max(1.5f * largest, 0.02f * length(target.size()));
}

} // namespace cumadh::bake
