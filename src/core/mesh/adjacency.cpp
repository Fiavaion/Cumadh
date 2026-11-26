#include "core/mesh/adjacency.h"

#include "core/mesh/mesh.h"

#include <algorithm>

namespace cumadh {
namespace {

// Packs (row, value) into one 64-bit key so that sorting the keys sorts by row first,
// then by value. This lets one std::sort do all the grouping work.
uint64_t packPair(uint32_t row, uint32_t value) { return (static_cast<uint64_t>(row) << 32) | value; }
uint32_t pairRow(uint64_t key) { return static_cast<uint32_t>(key >> 32); }
uint32_t pairValue(uint64_t key) { return static_cast<uint32_t>(key & 0xffffffffu); }

// Turns an unordered list of packed (row, value) pairs into CompressedRows with
// `rowCount` rows. Duplicate pairs are dropped and every row ends up ascending.
CompressedRows rowsFromPairs(uint32_t rowCount, std::vector<uint64_t>& pairs) {
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());

    CompressedRows rows;
    rows.starts.assign(static_cast<std::size_t>(rowCount) + 1, 0);
    rows.values.reserve(pairs.size());

    // Count each row's entries into starts[row + 1], then prefix-sum the counts so
    // starts[row] becomes the offset of the row's first value.
    for (uint64_t key : pairs) {
        ++rows.starts[pairRow(key) + 1];
        rows.values.push_back(pairValue(key));
    }
    for (uint32_t row = 0; row < rowCount; ++row) {
        rows.starts[row + 1] += rows.starts[row];
    }
    return rows;
}

// The edge table is built from one record per (edge, face) use, sorted so that all
// uses of an edge sit next to each other.
struct EdgeUse {
    uint64_t edgeKey; // packPair(min vertex, max vertex)
    uint32_t face;

    friend bool operator==(const EdgeUse&, const EdgeUse&) = default;
    friend bool operator<(const EdgeUse& a, const EdgeUse& b) {
        return a.edgeKey != b.edgeKey ? a.edgeKey < b.edgeKey : a.face < b.face;
    }
};

} // namespace

std::optional<uint32_t> Adjacency::findEdge(uint32_t a, uint32_t b) const {
    const Edge wanted{std::min(a, b), std::max(a, b)};
    const auto byVertices = [](const Edge& x, const Edge& y) {
        return x.v0 != y.v0 ? x.v0 < y.v0 : x.v1 < y.v1;
    };
    const auto it = std::lower_bound(edges.begin(), edges.end(), wanted, byVertices);
    if (it == edges.end() || *it != wanted) {
        return std::nullopt;
    }
    return static_cast<uint32_t>(it - edges.begin());
}

Adjacency buildAdjacency(const Mesh& mesh) {
    Adjacency adj;

    // Vertex -> faces.
    std::vector<uint64_t> vertexFacePairs;
    vertexFacePairs.reserve(mesh.corners.size());
    for (uint32_t face = 0; face < mesh.faceCount(); ++face) {
        for (uint32_t vertex : mesh.faceVertices(face)) {
            vertexFacePairs.push_back(packPair(vertex, face));
        }
    }
    adj.vertexFaces = rowsFromPairs(mesh.vertexCount(), vertexFacePairs);

    // Edges: every consecutive pair of corners in a face, including last -> first.
    std::vector<EdgeUse> uses;
    uses.reserve(mesh.corners.size());
    for (uint32_t face = 0; face < mesh.faceCount(); ++face) {
        const std::span<const uint32_t> verts = mesh.faceVertices(face);
        for (std::size_t i = 0; i < verts.size(); ++i) {
            const uint32_t a = verts[i];
            const uint32_t b = verts[(i + 1) % verts.size()];
            if (a == b) {
                continue; // degenerate corner pair, not an edge
            }
            uses.push_back(EdgeUse{packPair(std::min(a, b), std::max(a, b)), face});
        }
    }
    std::sort(uses.begin(), uses.end());
    uses.erase(std::unique(uses.begin(), uses.end()), uses.end());

    // Walk the sorted uses: a new edge starts wherever the edge key changes.
    adj.edgeFaces.starts.push_back(0);
    adj.edgeFaces.values.reserve(uses.size());
    for (std::size_t i = 0; i < uses.size(); ++i) {
        if (i == 0 || uses[i].edgeKey != uses[i - 1].edgeKey) {
            if (i != 0) {
                adj.edgeFaces.starts.push_back(static_cast<uint32_t>(adj.edgeFaces.values.size()));
            }
            adj.edges.push_back(Edge{pairRow(uses[i].edgeKey), pairValue(uses[i].edgeKey)});
        }
        adj.edgeFaces.values.push_back(uses[i].face);
    }
    if (!uses.empty()) {
        adj.edgeFaces.starts.push_back(static_cast<uint32_t>(adj.edgeFaces.values.size()));
    }

    // Vertex -> vertices: each edge makes its two ends neighbours of each other.
    std::vector<uint64_t> neighbourPairs;
    neighbourPairs.reserve(adj.edges.size() * 2);
    for (const Edge& edge : adj.edges) {
        neighbourPairs.push_back(packPair(edge.v0, edge.v1));
        neighbourPairs.push_back(packPair(edge.v1, edge.v0));
    }
    adj.vertexVertices = rowsFromPairs(mesh.vertexCount(), neighbourPairs);

    return adj;
}

} // namespace cumadh
