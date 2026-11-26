// Adjacency tables checked against small meshes whose answers can be worked out by hand.

#include "core/mesh/mesh.h"

#include <catch2/catch_test_macros.hpp>

#include <span>
#include <vector>

using cumadh::Edge;
using cumadh::Mesh;

namespace {

std::vector<uint32_t> toVector(std::span<const uint32_t> values) { return {values.begin(), values.end()}; }

// Unit cube:
//   0 (0,0,0)  1 (1,0,0)  2 (1,1,0)  3 (0,1,0)
//   4 (0,0,1)  5 (1,0,1)  6 (1,1,1)  7 (0,1,1)
// Faces wind counter-clockwise seen from outside.
Mesh makeCube() {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    mesh.addFace({0, 3, 2, 1}); // 0: bottom (z = 0)
    mesh.addFace({4, 5, 6, 7}); // 1: top    (z = 1)
    mesh.addFace({0, 1, 5, 4}); // 2: front  (y = 0)
    mesh.addFace({1, 2, 6, 5}); // 3: right  (x = 1)
    mesh.addFace({2, 3, 7, 6}); // 4: back   (y = 1)
    mesh.addFace({3, 0, 4, 7}); // 5: left   (x = 0)
    mesh.rebuildAdjacency();
    return mesh;
}

} // namespace

TEST_CASE("Single quad: four boundary edges", "[mesh][adjacency]") {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    mesh.addFace({0, 1, 2, 3});
    mesh.rebuildAdjacency();
    const cumadh::Adjacency& adj = mesh.adjacency;

    // Edges are stored once each, as (low, high), sorted.
    CHECK(adj.edges == std::vector<Edge>{{0, 1}, {0, 3}, {1, 2}, {2, 3}});
    for (uint32_t e = 0; e < adj.edges.size(); ++e) {
        CHECK(adj.isBoundaryEdge(e));
        CHECK_FALSE(adj.isNonManifoldEdge(e));
        CHECK(toVector(adj.facesAroundEdge(e)) == std::vector<uint32_t>{0});
    }

    for (uint32_t v = 0; v < 4; ++v) {
        CHECK(toVector(adj.facesAroundVertex(v)) == std::vector<uint32_t>{0});
    }
    CHECK(toVector(adj.verticesAroundVertex(0)) == std::vector<uint32_t>{1, 3});
    CHECK(toVector(adj.verticesAroundVertex(2)) == std::vector<uint32_t>{1, 3});

    // The diagonal is not an edge; lookups work in either vertex order.
    CHECK_FALSE(adj.findEdge(0, 2).has_value());
    REQUIRE(adj.findEdge(3, 0).has_value());
    CHECK(*adj.findEdge(3, 0) == 1);
    CHECK(*adj.findEdge(0, 3) == 1);
}

TEST_CASE("Cube: closed manifold", "[mesh][adjacency]") {
    const Mesh mesh = makeCube();
    const cumadh::Adjacency& adj = mesh.adjacency;

    // Euler characteristic of a sphere-like surface: V - E + F = 8 - 12 + 6 = 2.
    REQUIRE(adj.edges.size() == 12);
    CHECK(static_cast<int>(mesh.vertexCount()) - static_cast<int>(adj.edges.size()) +
              static_cast<int>(mesh.faceCount()) ==
          2);

    for (uint32_t e = 0; e < adj.edges.size(); ++e) {
        CHECK(adj.facesAroundEdge(e).size() == 2);
        CHECK_FALSE(adj.isBoundaryEdge(e));
        CHECK_FALSE(adj.isNonManifoldEdge(e));
    }

    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        CHECK(adj.facesAroundVertex(v).size() == 3);
        CHECK(adj.verticesAroundVertex(v).size() == 3);
    }

    CHECK(toVector(adj.verticesAroundVertex(0)) == std::vector<uint32_t>{1, 3, 4});
    CHECK(toVector(adj.facesAroundVertex(0)) == std::vector<uint32_t>{0, 2, 5});
    CHECK(toVector(adj.verticesAroundVertex(6)) == std::vector<uint32_t>{2, 5, 7});
    CHECK(toVector(adj.facesAroundVertex(6)) == std::vector<uint32_t>{1, 3, 4});

    // Edge 0-1 is shared by the bottom and front faces.
    REQUIRE(adj.findEdge(1, 0).has_value());
    CHECK(toVector(adj.facesAroundEdge(*adj.findEdge(1, 0))) == std::vector<uint32_t>{0, 2});
    // Opposite corners of a face are not joined by an edge.
    CHECK_FALSE(adj.findEdge(0, 6).has_value());
    CHECK_FALSE(adj.findEdge(0, 2).has_value());
}

TEST_CASE("Non-manifold edge: three triangles share one edge", "[mesh][adjacency]") {
    // A "fan of pages" around the spine 0-1.
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0.5f, 1, 0}, {0.5f, -1, 0}, {0.5f, 0, 1}};
    mesh.addFace({0, 1, 2});
    mesh.addFace({1, 0, 3});
    mesh.addFace({0, 1, 4});
    mesh.rebuildAdjacency();
    const cumadh::Adjacency& adj = mesh.adjacency;

    // The spine plus two boundary edges per page.
    REQUIRE(adj.edges.size() == 7);

    const auto spine = adj.findEdge(0, 1);
    REQUIRE(spine.has_value());
    CHECK(adj.isNonManifoldEdge(*spine));
    CHECK(toVector(adj.facesAroundEdge(*spine)) == std::vector<uint32_t>{0, 1, 2});

    int boundaryEdges = 0;
    for (uint32_t e = 0; e < adj.edges.size(); ++e) {
        if (adj.isBoundaryEdge(e)) {
            ++boundaryEdges;
        }
    }
    CHECK(boundaryEdges == 6);

    CHECK(toVector(adj.verticesAroundVertex(0)) == std::vector<uint32_t>{1, 2, 3, 4});
    CHECK(toVector(adj.verticesAroundVertex(2)) == std::vector<uint32_t>{0, 1});
    CHECK(toVector(adj.facesAroundVertex(1)) == std::vector<uint32_t>{0, 1, 2});
}

TEST_CASE("Degenerate corners and unused vertices", "[mesh][adjacency]") {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {5, 5, 5}}; // vertex 3 is unused
    mesh.addFace({0, 1, 1, 2});                                    // repeated vertex: 1-1 is not an edge
    mesh.rebuildAdjacency();
    const cumadh::Adjacency& adj = mesh.adjacency;

    CHECK(adj.edges == std::vector<Edge>{{0, 1}, {0, 2}, {1, 2}});
    CHECK(toVector(adj.facesAroundVertex(1)) == std::vector<uint32_t>{0}); // listed once
    CHECK(adj.facesAroundVertex(3).empty());
    CHECK(adj.verticesAroundVertex(3).empty());
}

TEST_CASE("Empty mesh has empty tables", "[mesh][adjacency]") {
    Mesh mesh;
    mesh.rebuildAdjacency();
    CHECK(mesh.adjacency.edges.empty());
    CHECK(mesh.adjacency.vertexFaces.rowCount() == 0);
    CHECK_FALSE(mesh.adjacency.findEdge(0, 1).has_value());
}
