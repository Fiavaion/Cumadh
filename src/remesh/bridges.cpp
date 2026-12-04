#include "remesh/bridges.h"

#include "core/math/parallel_for.h"
#include "remesh/closest_point.h"
#include "remesh/guide_field.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace cumadh::remesh {

std::vector<Vec3> bridgeCentres(const Mesh& base, const bake::SourceSurface& surface) {
    std::vector<Vec3> normal(base.vertexCount());
    std::vector<Vec3> point(base.vertexCount());
    parallelFor(base.vertexCount(), 1024, [&](std::size_t begin, std::size_t end) {
        for (std::size_t v = begin; v < end; ++v) {
            const ClosestPoint nearest = closestPoint(*surface.bvh, *surface.mesh, base.positions[v]);
            if (nearest.found) {
                point[v] = nearest.point;
                normal[v] = normalize(surface.normals[nearest.triangle[0]] * nearest.barycentric.x +
                                      surface.normals[nearest.triangle[1]] * nearest.barycentric.y +
                                      surface.normals[nearest.triangle[2]] * nearest.barycentric.z);
            }
        }
    });
    std::vector<Vec3> centres;
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        const std::span<const uint32_t> v = base.faceVertices(f);
        bool bridge = false;
        for (std::size_t i = 0; i < v.size() && !bridge; ++i) {
            for (std::size_t j = i + 1; j < v.size() && !bridge; ++j) {
                const uint32_t a = v[i];
                const uint32_t b = v[j];
                const Vec3 across = point[b] - point[a];
                bridge = dot(normal[a], normal[b]) < kBridgeCosine && dot(across, normal[a]) < 0.0f &&
                         dot(across, normal[b]) > 0.0f;
            }
        }
        if (bridge) {
            Vec3 centre;
            for (const uint32_t c : v) {
                centre += base.positions[c];
            }
            centres.push_back(centre * (1.0f / static_cast<float>(v.size())));
        }
    }
    return centres;
}

// A grid of cells kBridgeReach sides wide; each vertex is weighed by its nearest centre.
void raiseDensity(std::vector<float>& density, const Mesh& tri, std::span<const Vec3> centres, float side) {
    if (density.size() != tri.vertexCount() || centres.empty() || !(side > 0.0f)) {
        return;
    }
    const float reach = kBridgeReach * side;
    const auto cellOf = [reach](Vec3 p) {
        return std::array<int64_t, 3>{static_cast<int64_t>(std::floor(p.x / reach)),
                                      static_cast<int64_t>(std::floor(p.y / reach)),
                                      static_cast<int64_t>(std::floor(p.z / reach))};
    };
    const auto key = [](int64_t x, int64_t y, int64_t z) {
        constexpr int64_t kMask = (int64_t{1} << 21) - 1;
        return static_cast<uint64_t>(((x & kMask) << 42) | ((y & kMask) << 21) | (z & kMask));
    };
    std::unordered_map<uint64_t, std::vector<uint32_t>> cells;
    for (uint32_t i = 0; i < centres.size(); ++i) {
        const std::array<int64_t, 3> c = cellOf(centres[i]);
        cells[key(c[0], c[1], c[2])].push_back(i);
    }
    parallelFor(tri.vertexCount(), 1024, [&](std::size_t begin, std::size_t end) {
        for (std::size_t v = begin; v < end; ++v) {
            const Vec3 p = tri.positions[v];
            const std::array<int64_t, 3> c = cellOf(p);
            float nearest = reach;
            for (int64_t dx = -1; dx <= 1; ++dx) {
                for (int64_t dy = -1; dy <= 1; ++dy) {
                    for (int64_t dz = -1; dz <= 1; ++dz) {
                        const auto found = cells.find(key(c[0] + dx, c[1] + dy, c[2] + dz));
                        if (found == cells.end()) {
                            continue;
                        }
                        for (const uint32_t i : found->second) {
                            nearest = std::min(nearest, length(centres[i] - p));
                        }
                    }
                }
            }
            density[v] *= 1.0f + (kBridgeBoost - 1.0f) * guideWeight(nearest, kBridgeBand * side, reach);
        }
    });
}

} // namespace cumadh::remesh
