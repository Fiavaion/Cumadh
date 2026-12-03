#include "remesh/remesh_density.h"

#include "bake/correspondence.h"
#include "core/math/parallel_for.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/freeze_mask.h"
#include "core/mesh/normals.h"
#include "core/multires/tangent_frame.h"
#include "remesh/vertex_smoothing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>

namespace cumadh::remesh {
namespace {

// The rays of surfaceThickness: the inward normal and six around it at kConeDegrees, so a
// vertex on the rim of a wall (whose normal points along the wall) still sees the wall's
// thickness on some of them; the median ignores the few that run along the wall.
constexpr int kThicknessRays = 7;
constexpr float kConeCosine = 0.8660254f; // cos 30 degrees
constexpr float kConeSine = 0.5f;

// A wall wants quads this many times narrower than it is thick: its rim, a half turn about
// 1.6 thicknesses long, then gets about three quads around it, as a rounded edge needs to keep
// its shape. Thinness is looked for out to as many target quad sides: a thicker wall is not thin.
constexpr float kQuadsAcrossThickness = 2.0f;
constexpr float kThicknessReach = kQuadsAcrossThickness;

// The curvature density's ceiling (1 + 4: ADR-024).
constexpr float kMaxCurvatureDensity = 4.0f;

float median(std::array<float, kThicknessRays> values) {
    std::nth_element(values.begin(), values.begin() + kThicknessRays / 2, values.end());
    return values[kThicknessRays / 2];
}

// Each vertex's share of the surface's area (a third of its triangles').
std::vector<double> vertexAreas(const Mesh& tri) {
    std::vector<double> area(tri.vertexCount(), 0.0);
    for (uint32_t f = 0; f < tri.faceCount(); ++f) {
        const double third = static_cast<double>(length(polygonNormalTimesTwoArea(tri, f))) / 6.0;
        for (const uint32_t v : tri.faceVertices(f)) {
            area[v] += third;
        }
    }
    return area;
}

} // namespace

std::vector<float> surfaceThickness(const Mesh& tri, float maxDistance) {
    std::vector<float> thickness(tri.vertexCount(), maxDistance);
    bake::SourceSurface surface;
    std::string error;
    if (tri.vertexCount() == 0 || !(maxDistance > 0.0f) ||
        !bake::buildSourceSurface(tri, true, surface, error)) {
        return thickness;
    }
    // Rays start this far from the vertex, so they do not hit its own triangles.
    const float self = 1e-3f * maxDistance;
    // The median distance to the first surface along the cone of rays about `axis` from `p`.
    const auto coneMedian = [&](Vec3 p, Vec3 axis) {
        const Vec3 t = anyPerpendicular(axis);
        const Vec3 b = cross(axis, t);
        std::array<float, kThicknessRays> distances{};
        for (int r = 0; r < kThicknessRays; ++r) {
            Vec3 direction = axis;
            if (r > 0) {
                const float phi = 2.0f * 3.14159265f * static_cast<float>(r - 1) / (kThicknessRays - 1);
                direction =
                    normalize(axis * kConeCosine + (t * std::cos(phi) + b * std::sin(phi)) * kConeSine);
            }
            const std::optional<RayHit> hit = surface.bvh->raycast(tri, Ray{p + direction * self, direction});
            distances[static_cast<std::size_t>(r)] =
                hit ? std::min(maxDistance, self + hit->distance) : maxDistance;
        }
        return median(distances);
    };
    parallelFor(tri.vertexCount(), 512, [&](std::size_t begin, std::size_t end) {
        for (std::size_t v = begin; v < end; ++v) {
            const Vec3 n = surface.normals[v];
            if (!(dot(n, n) > 0.0f)) {
                continue;
            }
            const Vec3 outward = normalize(n);
            thickness[v] =
                std::min(coneMedian(tri.positions[v], -outward), coneMedian(tri.positions[v], outward));
        }
    });
    return thickness;
}

std::vector<float> adaptiveDensity(const Mesh& tri, uint32_t targetFaces) {
    const QuadScale scale = quadScale(tri, targetFaces);
    std::vector<float> curvature = smoothVertexValues(tri, relativeCurvature(tri), scale.passes);
    double mean = 0.0;
    for (const float k : curvature) {
        mean += static_cast<double>(k) / static_cast<double>(curvature.size());
    }
    const std::vector<float> thickness = surfaceThickness(tri, kThicknessReach * scale.side);
    std::vector<float> thin(tri.vertexCount(), 1.0f);
    for (uint32_t v = 0; v < tri.vertexCount(); ++v) {
        const float ratio =
            thickness[v] > 0.0f ? kQuadsAcrossThickness * scale.side / thickness[v] : kMaxDensityRatio;
        thin[v] = std::clamp(ratio * ratio, 1.0f, kMaxDensityRatio * kMaxDensityRatio);
    }
    // A thin spot is often a line a vertex or two wide (the mouth's slit, a rim's edge), which
    // the smoothing below would thin out to nothing: it is first spread to every vertex within
    // about a quad's side, the larger value kept.
    const Adjacency adjacency = buildAdjacency(tri);
    const auto rings = static_cast<int>(
        std::clamp(std::round(scale.edge > 0.0f ? scale.side / scale.edge : 1.0f), 1.0f, 32.0f));
    for (int ring = 0; ring < rings; ++ring) {
        std::vector<float> spread = thin;
        for (uint32_t v = 0; v < tri.vertexCount(); ++v) {
            for (const uint32_t n : adjacency.verticesAroundVertex(v)) {
                spread[v] = std::max(spread[v], thin[n]);
            }
        }
        thin = std::move(spread);
    }
    std::vector<float> density(tri.vertexCount(), 1.0f);
    for (uint32_t v = 0; v < tri.vertexCount(); ++v) {
        const float bent =
            mean > 0.0 ? 1.0f + std::min(kMaxCurvatureDensity, static_cast<float>(curvature[v] / mean))
                       : 1.0f;
        density[v] = std::max(bent, thin[v]);
    }
    density = smoothVertexValues(tri, std::move(density), scale.passes);
    // The cap against the area-weighted mean, which the cap itself lowers: a few rounds settle it.
    const std::vector<double> area = vertexAreas(tri);
    for (int round = 0; round < 4; ++round) {
        double total = 0.0;
        double weighted = 0.0;
        for (uint32_t v = 0; v < tri.vertexCount(); ++v) {
            total += area[v];
            weighted += area[v] * static_cast<double>(density[v]);
        }
        if (!(total > 0.0)) {
            break;
        }
        const auto cap = static_cast<float>(kMaxDensityRatio * weighted / total);
        for (float& d : density) {
            d = std::min(d, cap);
        }
    }
    return density;
}

} // namespace cumadh::remesh
