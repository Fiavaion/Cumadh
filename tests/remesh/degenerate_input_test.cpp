// Degenerate remesh inputs end with an error, fast (src/remesh/remesh.cpp's area check and
// QuadriFlow's split bound, third_party/quadriflow/README.cumadh.md; ADR-024). Before them a
// mesh with every vertex on one line made QuadriFlow's set-up split edges until the machine
// ran out of memory, and Cancel could not stop it (M5 review, 2026-10-09).
//
// Hidden ([.]) from ctest's discovery: the tests/CMakeLists.txt test
// cumadh_remesh_degenerate_input runs them with a timeout, so a regression fails the suite
// instead of hanging it. `cumadh_headless "[remesh]"` runs them too.

#include "core/mesh/primitives.h"
#include "remesh/quad_remesh.h"
#include "remesh/remesh.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <utility>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

// A 96-quad sphere with its y and z scaled by `thickness` (0: every vertex on the x axis).
Mesh flattenedSphere(float thickness) {
    Mesh mesh = makeQuadSphere(4);
    for (Vec3& p : mesh.positions) {
        p = {p.x, thickness * p.y, thickness * p.z};
    }
    return mesh;
}

struct Timed {
    RemeshResult result;
    double seconds = 0.0;
};

Timed remeshTimed(Mesh surface) {
    RemeshSource source;
    source.surface = std::move(surface);
    RemeshOptions options;
    options.targetFaces = 100;
    options.levels = 1;
    ReprojectSettings levels;
    levels.levels = options.levels;
    const auto start = std::chrono::steady_clock::now();
    Timed timed;
    timed.result = remeshSurface(source, options, levels, {});
    timed.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return timed;
}

} // namespace

// QA 2026-10: a single triangle sat at 27 % for 8 s before failing.
TEST_CASE("A surface of a few triangles is refused before QuadriFlow", "[remesh][degenerate][.]") {
    Mesh triangle;
    triangle.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    triangle.addFace({0, 1, 2});
    const Timed one = remeshTimed(triangle);
    INFO(one.result.error);
    CHECK_FALSE(one.result.ok);
    CHECK(one.result.error.find("only 1 triangle,") != std::string::npos);
    CHECK(one.seconds < 1.0);
    // A cube, six quads, is enough.
    CHECK(2 * makeQuadSphere(1).faceCount() >= kMinimumRemeshTriangles);
}

TEST_CASE("A surface with no area is refused before QuadriFlow", "[remesh][degenerate][.]") {
    const Timed timed = remeshTimed(flattenedSphere(0.0f));
    INFO(timed.result.error);
    CHECK_FALSE(timed.result.ok);
    CHECK_FALSE(timed.result.mesh.has_value());
    CHECK(timed.result.error.find("no area") != std::string::npos);
    CHECK(timed.seconds < 5.0);
}

TEST_CASE("A surface too thin for the target ends QuadriFlow's set-up with an error",
          "[remesh][degenerate][.]") {
    SECTION("passing the area check, through the whole remesh") {
        // A needle 1e-6 of the diagonal thick: area about 2.5e-6 x diagonal^2, far above the
        // area check's 1e-10, but a quad of a 100-quad target is some 2 500 times shorter
        // than the edges, which QuadriFlow would split along the needle most of a million
        // times (over 60 s in a debug build before the bound).
        const Timed timed = remeshTimed(flattenedSphere(1e-6f));
        INFO(timed.result.error);
        CHECK_FALSE(timed.result.ok);
        CHECK(timed.result.error.find("too thin") != std::string::npos);
        CHECK(timed.seconds < 5.0);
    }
    SECTION("with no area at all, given to QuadriFlow directly") {
        const Mesh line = flattenedSphere(0.0f);
        Mesh triangles;
        triangles.positions = line.positions;
        for (uint32_t f = 0; f < line.faceCount(); ++f) {
            const std::span<const uint32_t> v = line.faceVertices(f);
            triangles.addFace({v[0], v[1], v[2]});
            triangles.addFace({v[0], v[2], v[3]});
        }
        QuadRemeshInput input;
        input.triangles = &triangles;
        input.targetFaces = 100;
        const QuadRemeshOutput out = quadRemesh(input, {});
        INFO(out.error);
        CHECK_FALSE(out.ok);
        CHECK(out.error.find("no area") != std::string::npos);
        CHECK(out.seconds < 5.0);
    }
}
