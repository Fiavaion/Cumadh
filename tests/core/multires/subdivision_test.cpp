// One Catmull-Clark step through OpenSubdiv (core/multires/subdivision.h, ADR-008).

#include "core/mesh/edges.h"
#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"
#include "core/multires/memory_estimate.h"
#include "core/multires/subdivision.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using cumadh::Mesh;
using cumadh::Vec2;
using cumadh::Vec3;

namespace {

bool near(Vec3 a, Vec3 b, float tolerance = 1e-5f) { return cumadh::length(a - b) <= tolerance; }
bool near(Vec2 a, Vec2 b, float tolerance = 1e-5f) { return cumadh::length(a - b) <= tolerance; }

// The cube [-1, 1]^3, six quads wound counter-clockwise from outside, with one UV
// island per face (the unit square), so every vertex sits on a UV seam.
Mesh cube(bool withUvs) {
    Mesh mesh;
    for (int i = 0; i < 8; ++i) {
        mesh.positions.push_back({(i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f, (i & 4) ? 1.0f : -1.0f});
    }
    mesh.addFace({1, 3, 7, 5}); // +X
    mesh.addFace({0, 4, 6, 2}); // -X
    mesh.addFace({2, 6, 7, 3}); // +Y
    mesh.addFace({0, 1, 5, 4}); // -Y
    mesh.addFace({4, 5, 7, 6}); // +Z
    mesh.addFace({0, 2, 3, 1}); // -Z
    if (withUvs) {
        for (int f = 0; f < 6; ++f) {
            mesh.uvs.insert(mesh.uvs.end(), {{0, 0}, {1, 0}, {1, 1}, {0, 1}});
        }
    }
    return mesh;
}

// An open n x n grid of unit quads in the z = 0 plane, UVs = (x, y) / n.
Mesh grid(int n) {
    Mesh mesh;
    for (int y = 0; y <= n; ++y) {
        for (int x = 0; x <= n; ++x) {
            mesh.positions.push_back({float(x), float(y), 0});
        }
    }
    const auto at = [n](int x, int y) { return static_cast<uint32_t>(y * (n + 1) + x); };
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            mesh.addFace({at(x, y), at(x + 1, y), at(x + 1, y + 1), at(x, y + 1)});
            for (const auto& [cx, cy] : {std::pair{x, y}, {x + 1, y}, {x + 1, y + 1}, {x, y + 1}}) {
                mesh.uvs.push_back({float(cx) / float(n), float(cy) / float(n)});
            }
        }
    }
    return mesh;
}

cumadh::LevelCounts countsOf(const Mesh& mesh) {
    return {mesh.positions.size(), cumadh::uniqueEdges(mesh).size(), mesh.faces.size(), mesh.corners.size(),
            !mesh.uvs.empty()};
}

} // namespace

TEST_CASE("Subdivision: Catmull-Clark counts on a cube and a quad sphere", "[core][multires]") {
    // A closed all-quad genus-0 surface has V = F + 2; each step multiplies F by 4.
    for (const uint32_t n : {1u, 4u}) {
        Mesh level = cumadh::makeQuadSphere(n);
        for (int k = 1; k <= 3; ++k) {
            const cumadh::LevelCounts predicted = cumadh::refinedCounts(countsOf(level));
            const cumadh::SubdivisionResult result = cumadh::subdivide(level, level.positions);
            REQUIRE(result.ok());
            CHECK(result.coarseEdges == cumadh::uniqueEdges(level).size());
            level = result.mesh;
            const uint64_t faces = 6ull * n * n * (1ull << (2 * k));
            CHECK(level.faces.size() == faces);
            CHECK(level.positions.size() == faces + 2);
            CHECK(level.corners.size() == 4 * faces);
            for (const cumadh::Face& face : level.faces) {
                REQUIRE(face.cornerCount == 4);
            }
            CHECK(countsOf(level) == predicted); // edges too: E' = 2E + C
        }
    }
}

TEST_CASE("Subdivision: the cube's corners move to Catmull-Clark's (Q + 2R + (n - 3)P) / n",
          "[core][multires]") {
    const Mesh coarse = cube(false);
    const cumadh::SubdivisionResult result = cumadh::subdivide(coarse, coarse.positions);
    REQUIRE(result.ok());
    // Children of vertices come first, in the same order. A cube corner has valence 3:
    // face points average Q = (1/3)(1,1,1), edge midpoints R = (2/3)(1,1,1), so the
    // corner goes to (Q + 2R) / 3 = (5/9)(1,1,1) (times the corner's signs).
    for (uint32_t v = 0; v < 8; ++v) {
        REQUIRE(near(result.mesh.positions[v], coarse.positions[v] * (5.0f / 9.0f)));
    }
    // Face points (the centroids of the sides) are the six unit axis points.
    int facePoints = 0;
    for (const Vec3& p : result.mesh.positions) {
        const float sum = std::fabs(p.x) + std::fabs(p.y) + std::fabs(p.z);
        const float largest = std::max({std::fabs(p.x), std::fabs(p.y), std::fabs(p.z)});
        facePoints += (sum == 1.0f && largest == 1.0f) ? 1 : 0;
    }
    CHECK(facePoints == 6);
}

TEST_CASE("Subdivision: open borders keep their corners (VTX_BOUNDARY_EDGE_AND_CORNER)", "[core][multires]") {
    const Mesh coarse = grid(2);
    const cumadh::SubdivisionResult result = cumadh::subdivide(coarse, coarse.positions);
    REQUIRE(result.ok());
    for (const uint32_t corner : {0u, 2u, 6u, 8u}) {
        CHECK(result.mesh.positions[corner] == coarse.positions[corner]);
    }
    // A border vertex that is not a corner is smoothed along the border only: vertex
    // (1, 0) stays at (1, 0) on this straight edge, and nothing leaves the plane.
    CHECK(near(result.mesh.positions[1], {1, 0, 0}));
    for (const Vec3& p : result.mesh.positions) {
        REQUIRE(p.z == 0.0f);
    }
}

TEST_CASE("Subdivision: UVs are face-varying, with island corners pinned", "[core][multires]") {
    SECTION("a flat grid's UVs follow its positions") {
        // UV = position / 2 on the coarse grid, and the flat grid stays linear, so the
        // refined UVs must equal the refined positions / 2 at every corner.
        const Mesh coarse = grid(2);
        const cumadh::SubdivisionResult result = cumadh::subdivide(coarse, coarse.positions);
        REQUIRE(result.ok());
        const Mesh& fine = result.mesh;
        REQUIRE(fine.uvs.size() == fine.corners.size());
        for (std::size_t c = 0; c < fine.corners.size(); ++c) {
            const Vec3 p = fine.positions[fine.corners[c]];
            REQUIRE(near(fine.uvs[c], Vec2{p.x / 2.0f, p.y / 2.0f}));
        }
    }
    SECTION("UVs inside an island are smoothed, not bilinear") {
        // Nudge the grid's middle vertex in UV space. Smoothed UVs (Catmull-Clark rules,
        // as for positions) pull its child back toward its neighbours; bilinear UVs
        // (FVAR_LINEAR_ALL) would keep 0.6 exactly. The island's corners stay put.
        Mesh coarse = grid(2);
        for (std::size_t c = 0; c < coarse.corners.size(); ++c) {
            if (coarse.corners[c] == 4) { // the middle vertex, (1, 1)
                coarse.uvs[c] = {0.6f, 0.5f};
            }
        }
        const cumadh::SubdivisionResult result = cumadh::subdivide(coarse, coarse.positions);
        REQUIRE(result.ok());
        const Mesh& fine = result.mesh;
        for (std::size_t c = 0; c < fine.corners.size(); ++c) {
            if (fine.corners[c] == 4) { // children of vertices keep their numbers
                CHECK(fine.uvs[c].x > 0.5f);
                CHECK(fine.uvs[c].x < 0.6f - 0.01f);
            }
            if (fine.corners[c] == 0) {
                CHECK(fine.uvs[c] == Vec2{0, 0});
            }
        }
    }
    SECTION("seams stay seams and island corners stay where they were") {
        const Mesh coarse = cube(true);
        const cumadh::SubdivisionResult result = cumadh::subdivide(coarse, coarse.positions);
        REQUIRE(result.ok());
        const Mesh& fine = result.mesh;
        REQUIRE(fine.uvs.size() == fine.corners.size());
        // Each side is its own island: its four children tile the unit square, and the
        // island's corners (FVAR_LINEAR_CORNERS_ONLY) keep UVs 0 and 1 exactly.
        int pinned = 0;
        for (std::size_t c = 0; c < fine.corners.size(); ++c) {
            const Vec2 uv = fine.uvs[c];
            REQUIRE(uv.x >= 0.0f);
            REQUIRE(uv.x <= 1.0f);
            REQUIRE(uv.y >= 0.0f);
            REQUIRE(uv.y <= 1.0f);
            pinned += (uv.x == 0.0f || uv.x == 1.0f) && (uv.y == 0.0f || uv.y == 1.0f) ? 1 : 0;
        }
        CHECK(pinned == 6 * 4); // one per island corner
        // Corners of one vertex on a seam carry different UVs.
        const uint32_t corner0 = fine.corners[0];
        std::vector<Vec2> uvsOfVertex;
        for (std::size_t c = 0; c < fine.corners.size(); ++c) {
            if (fine.corners[c] == corner0) {
                uvsOfVertex.push_back(fine.uvs[c]);
            }
        }
        REQUIRE(uvsOfVertex.size() >= 2);
        bool differ = false;
        for (const Vec2 uv : uvsOfVertex) {
            differ = differ || !(uv == uvsOfVertex[0]);
        }
        CHECK(differ);
    }
}

TEST_CASE("Subdivision: smoothInto gives the positions subdivide gives", "[core][multires]") {
    Mesh coarse = cumadh::makeQuadSphere(3);
    const Mesh fine = cumadh::subdivide(coarse, coarse.positions).mesh;
    for (Vec3& p : coarse.positions) {
        p = Vec3{p.x * 1.5f, p.y, p.z - 0.25f};
    }
    const cumadh::SubdivisionResult expected = cumadh::subdivide(coarse, coarse.positions);
    std::vector<Vec3> smoothed(fine.positions.size());
    std::string error;
    REQUIRE(cumadh::smoothInto(coarse, coarse.positions, smoothed, error));
    CHECK(smoothed == expected.mesh.positions);

    std::vector<Vec3> wrongSize(fine.positions.size() + 1);
    CHECK_FALSE(cumadh::smoothInto(coarse, coarse.positions, wrongSize, error));
    CHECK_THAT(error, ContainsSubstring("does not belong"));
}

TEST_CASE("Subdivision: refuses faces with fewer than three corners", "[core][multires]") {
    Mesh mesh = cube(false);
    mesh.addFace({0, 1});
    const cumadh::SubdivisionResult result = cumadh::subdivide(mesh, mesh.positions);
    CHECK_FALSE(result.ok());
    CHECK_THAT(result.error, ContainsSubstring("fewer than three corners"));
}
