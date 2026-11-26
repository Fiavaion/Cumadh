#include "core/mesh/edges.h"

#include "core/mesh/mesh.h"

#include <algorithm>

namespace cumadh {

std::vector<Edge> uniqueEdges(const Mesh& mesh) {
    // Bucket every edge under its lower vertex ("compressed rows", as in adjacency.h):
    // row v holds the higher vertex of each edge whose lower vertex is v. Each row is
    // short (a vertex's valence), so sorting and de-duplicating it is cheap.
    const auto forEachEdge = [&mesh](auto&& visit) {
        for (uint32_t face = 0; face < mesh.faceCount(); ++face) {
            const std::span<const uint32_t> verts = mesh.faceVertices(face);
            for (std::size_t i = 0; i < verts.size(); ++i) {
                const uint32_t a = verts[i];
                const uint32_t b = verts[(i + 1) % verts.size()];
                if (a != b) {
                    visit(std::min(a, b), std::max(a, b));
                }
            }
        }
    };

    // Pass 1: count each row's entries into starts[row + 1], then prefix-sum.
    std::vector<uint32_t> starts(static_cast<std::size_t>(mesh.vertexCount()) + 1, 0);
    forEachEdge([&starts](uint32_t low, uint32_t) { ++starts[low + 1]; });
    for (std::size_t row = 0; row + 1 < starts.size(); ++row) {
        starts[row + 1] += starts[row];
    }

    // Pass 2: fill the rows. `cursor` is where the next value of each row goes.
    std::vector<uint32_t> highs(starts.back());
    std::vector<uint32_t> cursor(starts.begin(), starts.end() - 1);
    forEachEdge([&highs, &cursor](uint32_t low, uint32_t high) { highs[cursor[low]++] = high; });

    // Pass 3: sort and de-duplicate each row, emitting edges in (v0, v1) order.
    std::vector<Edge> edges;
    edges.reserve(highs.size() / 2); // closed manifold meshes use every edge twice
    for (uint32_t low = 0; low < mesh.vertexCount(); ++low) {
        const auto first = highs.begin() + starts[low];
        const auto last = highs.begin() + starts[low + 1];
        std::sort(first, last);
        const auto end = std::unique(first, last);
        for (auto it = first; it != end; ++it) {
            edges.push_back(Edge{low, *it});
        }
    }
    return edges;
}

} // namespace cumadh
