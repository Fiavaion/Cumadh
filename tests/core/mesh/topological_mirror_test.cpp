// Topological symmetry (core/mesh/topological_mirror.h, core/multires/mirror_levels.h;
// PRD M2 "Symmetry: ... topological" and its should-criterion; ADR-012).

#include "core/mesh/topological_mirror.h"

#include "core/multires/mirror_levels.h"
#include "core/multires/multires_mesh.h"
#include "mirror_test_meshes.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::test;

namespace {

// An edge of `mesh` whose two ends lie on the x = 0 plane.
Edge edgeOnXPlane(const Mesh& mesh) {
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t j = 0; j < v.size(); ++j) {
            const uint32_t a = v[j];
            const uint32_t b = v[(j + 1) % v.size()];
            if (std::fabs(mesh.positions[a].x) < 1e-6f && std::fabs(mesh.positions[b].x) < 1e-6f) {
                return Edge{std::min(a, b), std::max(a, b)};
            }
        }
    }
    FAIL("no edge on the x = 0 plane");
    return {};
}

// Counts the vertices whose map entry differs from `truth`.
std::size_t mismatches(const MirrorMap& map, const std::vector<uint32_t>& truth) {
    REQUIRE(map.vertex.size() == truth.size());
    std::size_t wrong = 0;
    for (std::size_t v = 0; v < truth.size(); ++v) {
        wrong += map.vertex[v] != truth[v] ? 1u : 0u;
    }
    return wrong;
}

} // namespace

TEST_CASE("Topological mirror of a quad sphere seeded on the x = 0 plane is the X reflection",
          "[mirror][symmetry]") {
    const Mesh sphere = makeQuadSphere(6);
    const std::vector<uint32_t> truth = geometricMirror(sphere.positions, 0, 1e-5f);
    const Edge seed = edgeOnXPlane(sphere);
    const MirrorResult result = buildTopologicalMirror(sphere, seed.v0, seed.v1);
    INFO(result.error);
    REQUIRE(result.ok());
    CHECK(result.map.mappedVertices == sphere.vertexCount());
    CHECK(mismatches(result.map, truth) == 0);
    CHECK(result.map.centreVertices > 0);
    for (uint32_t f = 0; f < sphere.faceCount(); ++f) {
        CHECK(result.map.face[f] != MirrorMap::kNone);
        CHECK(result.map.face[result.map.face[f]] == f); // an involution
    }
}

TEST_CASE("Head proxy: mirrored, shuffled numbering, asymmetric UVs - every vertex paired correctly",
          "[mirror][symmetry][should]") {
    // PRD M2 should-criterion: "Topological symmetry works on a mirrored-but-asymmetric-UV
    // head mesh".
    const HeadProxy head = makeHeadProxy(10);
    REQUIRE(head.mesh.uvs.size() == head.mesh.corners.size());
    std::size_t paired = 0;
    for (const uint32_t t : head.truth) {
        paired += t != kUnpaired ? 1u : 0u;
    }
    REQUIRE(paired == head.mesh.vertexCount()); // the proxy really is mirrored

    // The UVs are not mirrored: some pair of mirrored corners has u + u' far from 1 (or
    // any other reflection of u), so a UV-based mirror could not pair them.
    std::vector<float> uOfVertex(head.mesh.vertexCount(), -1.0f);
    for (std::size_t c = 0; c < head.mesh.corners.size(); ++c) {
        uOfVertex[head.mesh.corners[c]] = head.mesh.uvs[c].x;
    }
    std::size_t unmirroredUvs = 0;
    for (uint32_t v = 0; v < head.mesh.vertexCount(); ++v) {
        const float u = uOfVertex[v];
        const float w = uOfVertex[head.truth[v]];
        unmirroredUvs += std::fabs(u + w - 1.0f) > 0.05f && std::fabs(u - w) > 0.05f ? 1u : 0u;
    }
    CHECK(unmirroredUvs > head.mesh.vertexCount() / 4);

    SECTION("from the picked centre edge") {
        const MirrorResult result = buildTopologicalMirror(head.mesh, head.centreEdge.v0, head.centreEdge.v1);
        INFO(result.error);
        REQUIRE(result.ok());
        CHECK(result.map.mappedVertices == head.mesh.vertexCount());
        CHECK(mismatches(result.map, head.truth) == 0);
    }
    SECTION("from auto-detection") {
        Edge seed;
        const MirrorResult result = detectCentreEdge(head.mesh, 0, &seed);
        INFO(result.error);
        REQUIRE(result.ok());
        CHECK(mismatches(result.map, head.truth) == 0);
        CHECK(result.map.vertex[seed.v0] == seed.v0);
        CHECK(result.map.vertex[seed.v1] == seed.v1);
    }
}

TEST_CASE("A posed head (halves no longer mirrored in space) keeps its topological mirror",
          "[mirror][symmetry]") {
    const HeadProxy posed = makeHeadProxy(10, true);
    // Positions are no longer mirrored: the geometric mirror finds almost nothing.
    const std::vector<uint32_t> geometric = geometricMirror(posed.mesh.positions, 0, 1e-3f);
    std::size_t geometricPairs = 0;
    for (const uint32_t g : geometric) {
        geometricPairs += g != kUnpaired ? 1u : 0u;
    }
    CHECK(geometricPairs < posed.mesh.vertexCount() / 10);

    const MirrorResult result = buildTopologicalMirror(posed.mesh, posed.centreEdge.v0, posed.centreEdge.v1);
    INFO(result.error);
    REQUIRE(result.ok());
    CHECK(mismatches(result.map, posed.truth) == 0);
}

TEST_CASE("The topological mirror propagates to subdivision level 2", "[mirror][symmetry][multires]") {
    const HeadProxy head = makeHeadProxy(6);
    const MirrorResult base = buildTopologicalMirror(head.mesh, head.centreEdge.v0, head.centreEdge.v1);
    REQUIRE(base.ok());
    MultiresMesh mesh(head.mesh);
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);

    LevelMirrors mirrors(mesh.base(), base.map);
    // The panel reads the base map on the UI thread while the stroke worker extends the
    // levels (M2 review F12): extending must not move it, nor a level handed out.
    const MirrorMap* baseBefore = &mirrors.baseMap();
    const uint32_t pairedBefore = mirrors.baseMap().mappedVertices;
    std::string error;
    const MirrorMap* level1First = mirrors.forLevel(mesh, 1, &error);
    REQUIRE(level1First != nullptr);
    const MirrorMap* level2 = mirrors.forLevel(mesh, 2, &error);
    INFO(error);
    REQUIRE(level2 != nullptr);
    CHECK(&mirrors.baseMap() == baseBefore);
    CHECK(mirrors.baseMap().mappedVertices == pairedBefore);
    CHECK(mirrors.forLevel(mesh, 0, &error) == baseBefore);
    const Mesh& fine = mesh.level(2);
    CHECK(level2->mappedVertices == fine.vertexCount());

    // Independent check: the level's smoothed positions are mirrored in X (the base is),
    // to rounding, so the geometric mirror must agree vertex for vertex.
    const std::vector<uint32_t> truth = geometricMirror(fine.positions, 0, 1e-4f);
    CHECK(mismatches(*level2, truth) == 0);
    // And level 1 was built on the way.
    const MirrorMap* level1 = mirrors.forLevel(mesh, 1, &error);
    REQUIRE(level1 == level1First);
    CHECK(mismatches(*level1, geometricMirror(mesh.level(1).positions, 0, 1e-4f)) == 0);
}

TEST_CASE("A mirror built for one base refuses another", "[mirror][symmetry][multires]") {
    const Mesh sphere = makeQuadSphere(4);
    const Edge seed = edgeOnXPlane(sphere);
    const MirrorResult base = buildTopologicalMirror(sphere, seed.v0, seed.v1);
    REQUIRE(base.ok());
    LevelMirrors mirrors(sphere, base.map);
    const MultiresMesh other(makeQuadSphere(5));
    std::string error;
    CHECK(mirrors.forLevel(other, 0, &error) == nullptr);
    CHECK_FALSE(error.empty());
}

TEST_CASE("Detection fails gracefully on a topologically asymmetric mesh", "[mirror][symmetry]") {
    // A quad sphere with one face poked on the +X side only: no mirror exists.
    const Mesh sphere = makeQuadSphere(6);
    Mesh lopsided;
    lopsided.positions = sphere.positions;
    bool poked = false;
    for (uint32_t f = 0; f < sphere.faceCount(); ++f) {
        Vec3 c;
        for (const uint32_t v : sphere.faceVertices(f)) {
            c += sphere.positions[v];
        }
        if (!poked && c.x > 3.0f) { // a face near +X
            pokeFace(sphere, f, lopsided);
            poked = true;
        } else {
            lopsided.addFace(sphere.faceVertices(f));
        }
    }
    REQUIRE(poked);

    Edge detected{kUnpaired, kUnpaired};
    const MirrorResult result = detectCentreEdge(lopsided, 0, &detected);
    CHECK_FALSE(result.ok()); // the poke breaks the X mirror
    CHECK_FALSE(result.error.empty());
    CHECK(result.map.empty());
    CHECK(result.map.vertex.empty());
    CHECK(detected.v0 == kUnpaired); // untouched
    // The unpoked sphere is detected on the same axis (the failure is the poke's).
    CHECK(detectCentreEdge(sphere, 0).ok());
    // A picked edge on the broken plane fails too, with a reason.
    const Edge seed = edgeOnXPlane(lopsided);
    const MirrorResult picked = buildTopologicalMirror(lopsided, seed.v0, seed.v1);
    CHECK_FALSE(picked.ok());
    CHECK_FALSE(picked.error.empty());

    // Not an edge at all.
    CHECK_FALSE(buildTopologicalMirror(lopsided, 0, 0).ok());
    // An empty mesh.
    CHECK_FALSE(detectCentreEdge(Mesh{}, 0).ok());
}
