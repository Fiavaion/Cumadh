// The QuadriFlow driver and its clean-up (src/remesh/quad_remesh.h, mesh_cleanup.h; PRD M5
// "output >= 98 % quads; no non-manifold edges"; ADR-024).

#include "remesh/mesh_cleanup.h"
#include "remesh/quad_remesh.h"
#include "remesh_test_meshes.h"
#include "remesh_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

QuadRemeshOutput remeshScan(uint64_t triangles, uint32_t faces, uint32_t seed = 0) {
    static const Mesh scan = remesh_test::makeScanLikeMesh(triangles);
    QuadRemeshInput input;
    input.triangles = &scan;
    input.targetFaces = faces;
    input.seed = seed;
    return quadRemesh(input, {});
}

} // namespace

TEST_CASE("QuadriFlow remeshes a scan to all quads near the target, closed, manifold and facing out",
          "[remesh]") {
    QuadRemeshOutput out = remeshScan(30000, 800);
    INFO(out.error);
    REQUIRE(out.ok);
    cleanQuadMesh(out.mesh);
    const MeshStats stats = measureMesh(out.mesh);
    INFO("faces " << stats.faces() << ", quads " << stats.quads);
    CHECK(stats.quadFraction() >= 0.98);
    CHECK(stats.nonManifoldEdges == 0);
    CHECK(stats.boundaryEdges == 0);
    CHECK(stats.inconsistentEdges == 0);
    CHECK(stats.unusedVertices == 0);
    CHECK(stats.faces() > 600);
    CHECK(stats.faces() < 1000);
    CHECK(remesh_test::signedVolume(out.mesh) > 0.0); // outward, as the scan is
    // Every vertex lies near the scan's surface (radius 1 +- 0.09).
    for (const Vec3& p : out.mesh.positions) {
        const float r = length(p);
        REQUIRE(r > 0.85f);
        REQUIRE(r < 1.15f);
    }
}

TEST_CASE("The same input, options and seed give the same quads", "[remesh]") {
    const QuadRemeshOutput a = remeshScan(30000, 500, 3);
    const QuadRemeshOutput b = remeshScan(30000, 500, 3);
    REQUIRE(a.ok);
    REQUIRE(b.ok);
    CHECK(a.mesh.corners == b.mesh.corners);
    CHECK(a.mesh.positions.size() == b.mesh.positions.size());
    CHECK(remesh_test::oneSidedDeviation(a.mesh, b.mesh).max == 0.0);
}

TEST_CASE("Cancelling QuadriFlow returns no mesh", "[remesh]") {
    const Mesh scan = remesh_test::makeScanLikeMesh(20000);
    QuadRemeshInput input;
    input.triangles = &scan;
    input.targetFaces = 500;
    std::atomic<bool> cancel = false;
    RemeshControl control;
    control.cancel = &cancel;
    SECTION("before it starts") {
        cancel = true;
        const QuadRemeshOutput out = quadRemesh(input, control);
        CHECK(out.cancelled);
        CHECK_FALSE(out.ok);
        CHECK(out.mesh.faceCount() == 0);
    }
    SECTION("at its second step") {
        int reports = 0;
        control.progress = [&](double) {
            if (++reports == 2) {
                cancel = true;
            }
        };
        const QuadRemeshOutput out = quadRemesh(input, control);
        CHECK(out.cancelled);
        CHECK_FALSE(out.ok);
        CHECK(reports == 2); // nothing ran after the step that saw the cancel
    }
}

TEST_CASE("QuadriFlow's failures come back as errors", "[remesh]") {
    const Mesh empty;
    QuadRemeshInput input;
    input.triangles = &empty;
    const QuadRemeshOutput out = quadRemesh(input, {});
    CHECK_FALSE(out.ok);
    CHECK_FALSE(out.error.empty());
}

TEST_CASE("The clean-up drops degenerate, duplicate and non-manifold faces and unused vertices", "[remesh]") {
    Mesh mesh;
    for (int i = 0; i < 8; ++i) {
        mesh.positions.push_back({static_cast<float>(i % 3), static_cast<float>(i / 3), 0.0f});
    }
    mesh.addFace({0, 1, 4, 3});    // a quad
    mesh.addFace({1, 2, 2, 5, 4}); // a repeated corner: becomes a quad
    mesh.addFace({3, 4, 4, 3});    // two corners only: removed
    mesh.addFace({4, 3, 0, 1});    // the first quad again (another start): removed
    mesh.addFace({3, 4, 6});       // a third and fourth face on edge 3-4 with the first...
    mesh.addFace({4, 3, 7});
    const CleanupStats stats = cleanQuadMesh(mesh);
    CHECK(stats.degenerate == 1);
    CHECK(stats.duplicates == 1);
    CHECK(stats.nonManifold >= 1);
    const MeshStats after = measureMesh(mesh);
    CHECK(after.nonManifoldEdges == 0);
    CHECK(after.unusedVertices == 0);
    CHECK(after.quads == 2);
}
