// Normals, triangulation and unique edges: the mesh data the renderer uploads.

#include "core/mesh/edges.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"
#include "core/mesh/triangulate.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;
using cumadh::Edge;
using cumadh::Mesh;
using cumadh::Vec3;

namespace {

// Unit cube, faces wound counter-clockwise seen from outside (as in adjacency_test).
Mesh makeCube() {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    mesh.addFace({0, 3, 2, 1}); // z = 0
    mesh.addFace({4, 5, 6, 7}); // z = 1
    mesh.addFace({0, 1, 5, 4}); // y = 0
    mesh.addFace({1, 2, 6, 5}); // x = 1
    mesh.addFace({2, 3, 7, 6}); // y = 1
    mesh.addFace({3, 0, 4, 7}); // x = 0
    return mesh;
}

void checkVec(Vec3 actual, Vec3 expected, double tolerance = 1e-6) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, tolerance));
    CHECK_THAT(actual.y, WithinAbs(expected.y, tolerance));
    CHECK_THAT(actual.z, WithinAbs(expected.z, tolerance));
}

} // namespace

TEST_CASE("Normals: a flat quad in the XY plane faces +Z", "[mesh][normals]") {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {2, 0, 0}, {2, 1, 0}, {0, 1, 0}};
    mesh.addFace({0, 1, 2, 3});

    // Newell normal length is twice the area (2 x 1 quad -> 4).
    checkVec(cumadh::polygonNormalTimesTwoArea(mesh, 0), {0, 0, 4});
    for (const Vec3& n : cumadh::computeVertexNormals(mesh)) {
        checkVec(n, {0, 0, 1});
    }
}

TEST_CASE("Normals: reversing the winding flips the normal", "[mesh][normals]") {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    mesh.addFace({0, 2, 1});
    checkVec(cumadh::computeVertexNormals(mesh)[0], {0, 0, -1});
}

TEST_CASE("Normals: cube corners point diagonally outwards", "[mesh][normals]") {
    const Mesh cube = makeCube();
    const std::vector<Vec3> normals = cumadh::computeVertexNormals(cube);
    REQUIRE(normals.size() == 8);
    const float d = 1.0f / std::sqrt(3.0f);
    for (uint32_t v = 0; v < 8; ++v) {
        // Each corner touches three equal faces, so its normal is (+-1, +-1, +-1) / sqrt 3
        // pointing away from the cube's centre (0.5, 0.5, 0.5).
        const Vec3 p = cube.positions[v];
        const Vec3 expected{p.x > 0.5f ? d : -d, p.y > 0.5f ? d : -d, p.z > 0.5f ? d : -d};
        checkVec(normals[v], expected);
    }
}

TEST_CASE("Normals: faces weigh by their angle at the vertex, not their area", "[mesh][normals]") {
    // Vertex 0 is shared by a big triangle facing +Z (area 50) and a small one facing +X
    // (area 0.5), both with a right angle there. Angle weighting (MikkTSpace's and
    // Blender's, ADR-018) gives them equal say: the normal is halfway, whatever the areas.
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}, {0, 1, 0}, {0, 0, 1}};
    mesh.addFace({0, 1, 2}); // +Z, area 50
    mesh.addFace({0, 3, 4}); // +X, area 0.5
    const Vec3 n = cumadh::computeVertexNormals(mesh)[0];
    checkVec(n, cumadh::normalize(Vec3{1, 0, 1}));
}

TEST_CASE("Normals: far from the origin they stay accurate", "[mesh][normals]") {
    Mesh mesh;
    const float o = 100000.0f;
    mesh.positions = {{o, o, o}, {o + 0.01f, o, o}, {o, o + 0.01f, o}};
    mesh.addFace({0, 1, 2});
    checkVec(cumadh::computeVertexNormals(mesh)[2], {0, 0, 1}, 1e-3);
}

TEST_CASE("Normals: unused and degenerate-only vertices get zero", "[mesh][normals]") {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {5, 5, 5}};
    mesh.addFace({0, 1, 2}); // collinear, zero area
    for (const Vec3& n : cumadh::computeVertexNormals(mesh)) {
        CHECK(n == Vec3{});
    }
}

TEST_CASE("Triangulate: fans keep winding and skip faces under three corners", "[mesh][triangulate]") {
    Mesh mesh;
    mesh.positions.resize(10);
    mesh.addFace({0, 1, 2});          // triangle
    mesh.addFace({3, 4, 5, 6});       // quad
    mesh.addFace({7, 8});             // a two-corner "face" from a bad file: dropped
    mesh.addFace({0, 2, 4, 6, 8, 9}); // hexagon
    CHECK(cumadh::triangleCount(mesh) == 1 + 2 + 4);
    CHECK(cumadh::triangulateFaces(mesh) ==
          std::vector<uint32_t>{0, 1, 2, 3, 4, 5, 3, 5, 6, 0, 2, 4, 0, 4, 6, 0, 6, 8, 0, 8, 9});
}

TEST_CASE("Triangulate: an empty mesh gives no indices", "[mesh][triangulate]") {
    CHECK(cumadh::triangulateFaces(Mesh{}).empty());
    CHECK(cumadh::triangleCount(Mesh{}) == 0);
}

TEST_CASE("Unique edges: a cube has twelve", "[mesh][edges]") {
    Mesh cube = makeCube();
    const std::vector<Edge> edges = cumadh::uniqueEdges(cube);
    CHECK(edges.size() == 12);
    cube.rebuildAdjacency();
    CHECK(edges == cube.adjacency.edges); // same set, same order as full adjacency
}

TEST_CASE("Unique edges: boundaries, shared edges and degenerate pairs", "[mesh][edges]") {
    Mesh mesh;
    mesh.positions.resize(5);
    mesh.addFace({0, 1, 2});
    mesh.addFace({2, 1, 3}); // shares edge 1-2 with the first triangle
    mesh.addFace({3, 3, 4}); // degenerate pair 3-3 is not an edge
    const std::vector<Edge> edges = cumadh::uniqueEdges(mesh);
    CHECK(edges == std::vector<Edge>{{0, 1}, {0, 2}, {1, 2}, {1, 3}, {2, 3}, {3, 4}});
    mesh.rebuildAdjacency();
    CHECK(edges == mesh.adjacency.edges);
}
