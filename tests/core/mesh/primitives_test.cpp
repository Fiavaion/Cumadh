// Procedural meshes used by the viewport benchmark.

#include "core/math/bounds.h"
#include "core/mesh/edges.h"
#include "core/mesh/normals.h"
#include "core/mesh/primitives.h"
#include "core/mesh/triangulate.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using Catch::Matchers::WithinAbs;
using namespace cumadh;

TEST_CASE("A torus is a closed quad mesh of genus one", "[primitives]") {
    const Mesh torus = makeTorus(12, 8, 2.0f, 0.5f);
    CHECK(torus.vertexCount() == 96);
    CHECK(torus.faceCount() == 96);
    CHECK(triangleCount(torus) == 192);
    for (uint32_t face = 0; face < torus.faceCount(); ++face) {
        REQUIRE(torus.faceVertices(face).size() == 4);
    }
    // Closed: every edge is shared by two quads, so E = 4F / 2. Genus 1: V - E + F = 0.
    const auto edges = uniqueEdges(torus);
    CHECK(edges.size() == 192);
    CHECK(static_cast<long>(torus.vertexCount()) - static_cast<long>(edges.size()) +
              static_cast<long>(torus.faceCount()) ==
          0);

    const Aabb box = boundsOf(torus.positions);
    CHECK_THAT(box.max.x, WithinAbs(2.5, 1e-5));
    CHECK_THAT(box.max.y, WithinAbs(0.5, 1e-2)); // 8 tube segments reach 0.5 exactly at 90 degrees
    CHECK_THAT(box.min.y, WithinAbs(-0.5, 1e-2));
}

TEST_CASE("Torus faces wind outward", "[primitives]") {
    const Mesh torus = makeTorus(16, 8, 2.0f, 0.5f);
    // Vertex 0 is on the outer equator at +X; its normal must point along +X.
    const std::vector<Vec3> normals = computeVertexNormals(torus);
    CHECK(normals[0].x > 0.99f);
}

TEST_CASE("Benchmark torus sizes reach the requested triangle count", "[primitives]") {
    for (const uint64_t wanted : {100ull, 200'000ull, 20'000'000ull}) {
        const TorusSegments segments = torusSegmentsFor(wanted);
        const uint64_t triangles = 2ull * segments.ring * segments.tube;
        CHECK(triangles >= wanted);
        CHECK(triangles <= wanted + 2ull * segments.tube + 2); // at most one ring of quads over
        CHECK(segments.ring >= 3 * segments.tube - 3);         // quads close to square
    }
    const Mesh small = makeBenchmarkTorus(1000);
    CHECK(triangleCount(small) >= 1000);
}
