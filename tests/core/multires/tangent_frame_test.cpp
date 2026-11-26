// Tangent frames of a subdivision level (core/multires/tangent_frame.h, ADR-008).

#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"
#include "core/multires/tangent_frame.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using cumadh::Mesh;
using cumadh::TangentFrame;
using cumadh::Vec3;

namespace {

bool near(Vec3 a, Vec3 b, float tolerance = 1e-5f) { return cumadh::length(a - b) <= tolerance; }

// A 2 x 1 grid of quads in the z = 0 plane, counter-clockwise seen from +Z.
Mesh flatStrip() {
    Mesh mesh;
    mesh.positions = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {0, 1, 0}, {1, 1, 0}, {2, 1, 0}};
    mesh.addFace({0, 1, 4, 3});
    mesh.addFace({1, 2, 5, 4});
    return mesh;
}

} // namespace

TEST_CASE("Tangent frames: normal from the faces, tangent along the first face's next edge",
          "[core][multires]") {
    const Mesh mesh = flatStrip();
    const std::vector<TangentFrame> frames = cumadh::computeTangentFrames(mesh, mesh.positions);
    REQUIRE(frames.size() == 6);
    for (const TangentFrame& frame : frames) {
        CHECK(near(frame.normal, {0, 0, 1}));
    }
    // Vertex 1 is used first by face 0, where vertex 4 follows it: tangent +Y.
    CHECK(near(frames[1].tangent, {0, 1, 0}));
    // Vertex 0: face 0, next is vertex 1: +X. Vertex 4: face 0, next is vertex 3: -X.
    CHECK(near(frames[0].tangent, {1, 0, 0}));
    CHECK(near(frames[4].tangent, {-1, 0, 0}));
    // Right-handed: bitangent = normal x tangent.
    CHECK(near(frames[0].bitangent(), {0, 1, 0}));
}

TEST_CASE("Tangent frames are orthonormal and round-trip offsets", "[core][multires]") {
    const Mesh sphere = cumadh::makeQuadSphere(3);
    const std::vector<TangentFrame> frames = cumadh::computeTangentFrames(sphere, sphere.positions);
    const Vec3 offset{0.3f, -0.2f, 0.7f};
    for (std::size_t v = 0; v < frames.size(); ++v) {
        const TangentFrame& f = frames[v];
        REQUIRE(std::fabs(cumadh::length(f.normal) - 1.0f) < 1e-5f);
        REQUIRE(std::fabs(cumadh::length(f.tangent) - 1.0f) < 1e-5f);
        REQUIRE(std::fabs(cumadh::dot(f.normal, f.tangent)) < 1e-5f);
        // On a unit sphere the normal points outwards (area weighting tilts it a little
        // off the radius at the coarse sphere's seams).
        REQUIRE(cumadh::dot(f.normal, sphere.positions[v]) > 0.95f);
        REQUIRE(near(f.toLocal(f.toWorld(offset)), offset));
    }
}

TEST_CASE("Tangent frames turn with a rotated surface", "[core][multires]") {
    const Mesh sphere = cumadh::makeQuadSphere(2);
    // 90 degrees about Z: (x, y, z) -> (-y, x, z).
    const auto rotate = [](Vec3 p) { return Vec3{-p.y, p.x, p.z}; };
    std::vector<Vec3> turned;
    for (const Vec3& p : sphere.positions) {
        turned.push_back(rotate(p));
    }
    const std::vector<TangentFrame> before = cumadh::computeTangentFrames(sphere, sphere.positions);
    const std::vector<TangentFrame> after = cumadh::computeTangentFrames(sphere, turned);
    for (std::size_t v = 0; v < before.size(); ++v) {
        REQUIRE(near(after[v].normal, rotate(before[v].normal)));
        REQUIRE(near(after[v].tangent, rotate(before[v].tangent)));
    }
}

TEST_CASE("Tangent frames: fallbacks are deterministic", "[core][multires]") {
    SECTION("a vertex used by no face gets the world frame") {
        Mesh mesh = flatStrip();
        mesh.positions.push_back({5, 5, 5});
        const std::vector<TangentFrame> frames = cumadh::computeTangentFrames(mesh, mesh.positions);
        CHECK(frames[6].tangent == Vec3{1, 0, 0});
        CHECK(frames[6].normal == Vec3{0, 0, 1});
    }
    SECTION("an edge along the normal gives the perpendicular of the least aligned axis") {
        // Vertex 0's first face (0, 1, 2) leaves it along +Z. Faces 0 and 1 stand
        // upright with opposite normals (+Y and -Y) that cancel; face 2 lies flat, so
        // vertex 0's normal is exactly +Z, parallel to that first edge.
        Mesh mesh;
        mesh.positions = {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}};
        mesh.addFace({0, 1, 2});
        mesh.addFace({0, 1, 3});
        mesh.addFace({0, 2, 4});
        const std::vector<TangentFrame> frames = cumadh::computeTangentFrames(mesh, mesh.positions);
        CHECK(near(frames[0].normal, {0, 0, 1}));
        // Z is least aligned with X (a tie with Y goes to X): the tangent is Z x X = Y.
        CHECK(near(frames[0].tangent, {0, 1, 0}));
        CHECK(near(cumadh::anyPerpendicular({0, 0, 1}), {0, 1, 0}));
        CHECK(std::fabs(cumadh::dot(cumadh::anyPerpendicular(cumadh::normalize(Vec3{1, 1, 1})),
                                    Vec3{1, 1, 1})) < 1e-5f);
    }
}
