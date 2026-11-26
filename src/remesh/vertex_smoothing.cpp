#include "remesh/vertex_smoothing.h"

#include "core/math/parallel_for.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cumadh::remesh {

std::vector<float> smoothVertexValues(const Mesh& mesh, std::vector<float> values, uint32_t passes) {
    const uint32_t n = mesh.vertexCount();
    // The unique edges, then each vertex's neighbours as compressed rows.
    std::vector<uint64_t> edges;
    edges.reserve(mesh.corners.size());
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t k = 0; k < v.size(); ++k) {
            uint32_t a = v[k];
            uint32_t b = v[(k + 1) % v.size()];
            if (a > b) {
                std::swap(a, b);
            }
            if (a != b) {
                edges.push_back((static_cast<uint64_t>(a) << 32) | b);
            }
        }
    }
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    std::vector<uint32_t> start(n + 1, 0);
    for (const uint64_t e : edges) {
        ++start[static_cast<uint32_t>(e >> 32) + 1];
        ++start[static_cast<uint32_t>(e & 0xffffffffu) + 1];
    }
    for (uint32_t v = 0; v < n; ++v) {
        start[v + 1] += start[v];
    }
    std::vector<uint32_t> neighbours(start[n]);
    {
        std::vector<uint32_t> fill(start.begin(), start.end() - 1);
        for (const uint64_t e : edges) {
            const auto a = static_cast<uint32_t>(e >> 32);
            const auto b = static_cast<uint32_t>(e & 0xffffffffu);
            neighbours[fill[a]++] = b;
            neighbours[fill[b]++] = a;
        }
    }
    std::vector<float> next(n);
    for (uint32_t pass = 0; pass < passes; ++pass) {
        parallelFor(n, 1 << 15, [&](std::size_t begin, std::size_t end) {
            for (std::size_t v = begin; v < end; ++v) {
                const uint32_t count = start[v + 1] - start[v];
                if (count == 0) {
                    next[v] = values[v];
                    continue;
                }
                float sum = 0.0f;
                for (uint32_t k = start[v]; k < start[v + 1]; ++k) {
                    sum += values[neighbours[k]];
                }
                next[v] = 0.5f * values[v] + 0.5f * sum / static_cast<float>(count);
            }
        });
        values.swap(next);
    }
    return values;
}

QuadScale quadScale(const Mesh& mesh, uint32_t targetFaces) {
    double area = 0.0;
    double edgeLength = 0.0;
    uint64_t edgeCount = 0;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t k = 1; k + 1 < v.size(); ++k) {
            area += 0.5 * static_cast<double>(length(cross(mesh.positions[v[k]] - mesh.positions[v[0]],
                                                           mesh.positions[v[k + 1]] - mesh.positions[v[0]])));
        }
        for (std::size_t k = 0; k < v.size(); ++k) {
            edgeLength +=
                static_cast<double>(length(mesh.positions[v[(k + 1) % v.size()]] - mesh.positions[v[k]]));
            ++edgeCount;
        }
    }
    QuadScale scale;
    if (edgeCount == 0 || targetFaces == 0 || edgeLength <= 0.0) {
        return scale;
    }
    const double side = std::sqrt(area / static_cast<double>(targetFaces));
    const double edge = edgeLength / static_cast<double>(edgeCount);
    scale.side = static_cast<float>(side);
    scale.edge = static_cast<float>(edge);
    // Each pass spreads a value about 0.7 edges, so 2 (side / edge)^2 passes reach one side.
    scale.passes =
        static_cast<uint32_t>(std::clamp(std::round(2.0 * (side / edge) * (side / edge)), 1.0, 400.0));
    return scale;
}

} // namespace cumadh::remesh
