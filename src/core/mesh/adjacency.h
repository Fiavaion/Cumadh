#pragma once

// Adjacency tables for an indexed polygon mesh (ARCHITECTURE §2.1, ADR-001).
//
// Cumadh uses an indexed face list plus these tables instead of a half-edge structure.
// The tables answer the questions a sculpting brush asks ("which vertices touch this
// one?", "which faces share this edge?") and they tolerate non-manifold input, which a
// half-edge structure cannot represent. They are rebuilt whenever topology changes.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace cumadh {

struct Mesh;

// A table of variable-length rows stored in two flat arrays ("compressed sparse rows").
// Row i is values[starts[i]] .. values[starts[i + 1] - 1]; `starts` has rowCount() + 1
// entries. This keeps every row contiguous in memory without one vector per row.
struct CompressedRows {
    std::vector<uint32_t> starts;
    std::vector<uint32_t> values;

    std::size_t rowCount() const { return starts.empty() ? 0 : starts.size() - 1; }

    std::span<const uint32_t> row(uint32_t index) const {
        return {values.data() + starts[index], values.data() + starts[index + 1]};
    }
};

// An undirected edge between two distinct vertices, stored with v0 < v1.
struct Edge {
    uint32_t v0 = 0;
    uint32_t v1 = 0;

    friend bool operator==(const Edge&, const Edge&) = default;
};

struct Adjacency {
    CompressedRows vertexFaces;    // faces using each vertex, ascending
    CompressedRows vertexVertices; // vertices sharing an edge with each vertex, ascending
    std::vector<Edge> edges;       // every edge once, sorted by (v0, v1)
    CompressedRows edgeFaces;      // faces using each edge, ascending; parallel to `edges`

    std::span<const uint32_t> facesAroundVertex(uint32_t vertex) const { return vertexFaces.row(vertex); }
    std::span<const uint32_t> verticesAroundVertex(uint32_t vertex) const {
        return vertexVertices.row(vertex);
    }
    std::span<const uint32_t> facesAroundEdge(uint32_t edge) const { return edgeFaces.row(edge); }

    // Index into `edges` of the edge joining a and b (in either order), if there is one.
    std::optional<uint32_t> findEdge(uint32_t a, uint32_t b) const;

    // Edge classification by the number of faces that use the edge:
    // 1 = boundary, 2 = manifold interior, 3 or more = non-manifold.
    bool isBoundaryEdge(uint32_t edge) const { return facesAroundEdge(edge).size() == 1; }
    bool isNonManifoldEdge(uint32_t edge) const { return facesAroundEdge(edge).size() > 2; }
};

// Builds all adjacency tables for `mesh`.
// Precondition: every corner index is < mesh.positions.size().
// Degenerate corner pairs (the same vertex twice in a row) produce no edge.
Adjacency buildAdjacency(const Mesh& mesh);

} // namespace cumadh
