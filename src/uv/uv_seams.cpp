#include "uv/uv_seams.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace cumadh::uv {
namespace {

constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();

// Shortest paths along edges between painted vertices, from `from` over its group.
// Reuses `distance` and `previous` (whole-mesh arrays); resets the entries of `group`.
struct GroupPaths {
    const Mesh& mesh;
    const Adjacency& adjacency;
    const std::vector<uint8_t>& painted;
    std::vector<double>& distance;
    std::vector<uint32_t>& previous;

    // Runs Dijkstra from `from` and returns the farthest vertex reached (the lowest index
    // among equally far ones, so the result does not depend on queue order).
    uint32_t run(uint32_t from, const std::vector<uint32_t>& group) {
        for (const uint32_t v : group) {
            distance[v] = std::numeric_limits<double>::infinity();
            previous[v] = kNone;
        }
        using Item = std::pair<double, uint32_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
        distance[from] = 0.0;
        queue.push({0.0, from});
        while (!queue.empty()) {
            const auto [d, v] = queue.top();
            queue.pop();
            if (d > distance[v]) {
                continue;
            }
            for (const uint32_t w : adjacency.verticesAroundVertex(v)) {
                if (!painted[w]) {
                    continue;
                }
                const double step = length(mesh.positions[w] - mesh.positions[v]);
                if (d + step < distance[w]) {
                    distance[w] = d + step;
                    previous[w] = v;
                    queue.push({distance[w], w});
                }
            }
        }
        uint32_t farthest = from;
        for (const uint32_t v : group) {
            if (distance[v] > distance[farthest] || (distance[v] == distance[farthest] && v < farthest)) {
                farthest = v;
            }
        }
        return farthest;
    }
};

} // namespace

std::vector<Edge> seamPaths(const Mesh& mesh, const Adjacency& adjacency, std::span<const float> mask) {
    std::vector<Edge> edges;
    const std::size_t count = mesh.positions.size();
    if (mask.size() != count || adjacency.vertexVertices.rowCount() != count) {
        return edges;
    }
    std::vector<uint8_t> painted(count, 0);
    for (std::size_t v = 0; v < count; ++v) {
        painted[v] = mask[v] >= kSeamPainted ? 1 : 0;
    }
    std::vector<uint8_t> visited(count, 0);
    std::vector<double> distance(count, 0.0);
    std::vector<uint32_t> previous(count, kNone);
    GroupPaths paths{mesh, adjacency, painted, distance, previous};
    std::vector<uint32_t> group;
    for (uint32_t start = 0; start < count; ++start) {
        if (!painted[start] || visited[start]) {
            continue;
        }
        // The connected group of painted vertices around `start`.
        group.clear();
        group.push_back(start);
        visited[start] = 1;
        for (std::size_t i = 0; i < group.size(); ++i) {
            for (const uint32_t w : adjacency.verticesAroundVertex(group[i])) {
                if (painted[w] && !visited[w]) {
                    visited[w] = 1;
                    group.push_back(w);
                }
            }
        }
        if (group.size() < 2) {
            continue;
        }
        // The two ends: the farthest vertex from the start, then the farthest from it.
        const uint32_t end = paths.run(start, group);
        const uint32_t other = paths.run(end, group);
        for (uint32_t v = other; previous[v] != kNone; v = previous[v]) {
            const uint32_t u = previous[v];
            edges.push_back(Edge{std::min(u, v), std::max(u, v)});
        }
    }
    std::sort(edges.begin(), edges.end(),
              [](const Edge& a, const Edge& b) { return a.v0 != b.v0 ? a.v0 < b.v0 : a.v1 < b.v1; });
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    return edges;
}

} // namespace cumadh::uv
