#pragma once

// Measurements shared by the remesher's tests and its benchmark (ADR-024): the distance
// between two surfaces, and from points to a mesh's edges.

#include "bake/correspondence.h"
#include "core/math/parallel_for.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"
#include "remesh/closest_point.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <span>
#include <string>
#include <vector>

namespace cumadh::remesh_test {

struct Deviation {
    double max = 0.0;
    double mean = 0.0;
};

// How far `from`'s vertices are from `to`'s surface (nearest points).
inline Deviation oneSidedDeviation(const Mesh& from, const Mesh& to) {
    bake::SourceSurface surface;
    std::string error;
    if (!bake::buildSourceSurface(to, true, surface, error)) {
        return {1e30, 1e30};
    }
    std::mutex merge;
    Deviation result;
    double sum = 0.0;
    parallelFor(from.vertexCount(), 4096, [&](std::size_t begin, std::size_t end) {
        double localMax = 0.0;
        double localSum = 0.0;
        for (std::size_t v = begin; v < end; ++v) {
            const remesh::ClosestPoint nearest = remesh::closestPoint(*surface.bvh, to, from.positions[v]);
            const double d = nearest.found ? nearest.distance : 1e30;
            localMax = std::max(localMax, d);
            localSum += d;
        }
        const std::lock_guard lock(merge);
        result.max = std::max(result.max, localMax);
        sum += localSum;
    });
    result.mean = from.vertexCount() == 0 ? 0.0 : sum / from.vertexCount();
    return result;
}

// Both ways: the larger maximum and the mean of the two means.
inline Deviation twoSidedDeviation(const Mesh& a, const Mesh& b) {
    const Deviation ab = oneSidedDeviation(a, b);
    const Deviation ba = oneSidedDeviation(b, a);
    return {std::max(ab.max, ba.max), 0.5 * (ab.mean + ba.mean)};
}

inline float distanceToSegment(Vec3 p, Vec3 a, Vec3 b) {
    const Vec3 ab = b - a;
    const float lengthSquared = dot(ab, ab);
    const float t = lengthSquared > 0.0f ? std::clamp(dot(p - a, ab) / lengthSquared, 0.0f, 1.0f) : 0.0f;
    return length(p - (a + ab * t));
}

// The distance from each point to the nearest edge of `mesh` (brute force: test meshes).
inline std::vector<float> distancesToEdges(std::span<const Vec3> points, const Mesh& mesh) {
    std::vector<float> distances(points.size(), 1e30f);
    parallelFor(points.size(), 64, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
                const std::span<const uint32_t> v = mesh.faceVertices(f);
                for (std::size_t k = 0; k < v.size(); ++k) {
                    const float d = distanceToSegment(points[i], mesh.positions[v[k]],
                                                      mesh.positions[v[(k + 1) % v.size()]]);
                    distances[i] = std::min(distances[i], d);
                }
            }
        }
    });
    return distances;
}

inline double meanOf(const std::vector<float>& values) {
    double sum = 0.0;
    for (const float v : values) {
        sum += v;
    }
    return values.empty() ? 0.0 : sum / static_cast<double>(values.size());
}

// The mesh's surface area.
inline double areaOf(const Mesh& mesh) {
    double area = 0.0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        area += 0.5 * static_cast<double>(length(polygonNormalTimesTwoArea(mesh, f)));
    }
    return area;
}

// The volume a closed mesh encloses, signed: positive when its faces point outwards.
inline double signedVolume(const Mesh& mesh) {
    double volume = 0.0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t k = 1; k + 1 < v.size(); ++k) {
            const Vec3 a = mesh.positions[v[0]];
            const Vec3 b = mesh.positions[v[k]];
            const Vec3 c = mesh.positions[v[k + 1]];
            volume += static_cast<double>(dot(a, cross(b, c))) / 6.0;
        }
    }
    return volume;
}

} // namespace cumadh::remesh_test
