// Guide curves' anchors and their undo command (core/multires/guide_curves.h,
// core/undo/guide_commands.h; PRD M5 guide curves; ADR-026).

#include "core/mesh/primitives.h"
#include "core/multires/guide_curves.h"
#include "core/multires/multires_mesh.h"
#include "core/undo/guide_commands.h"
#include "core/undo/undo_stack.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <optional>
#include <random>
#include <vector>

using namespace cumadh;

namespace {

// A flat open mesh of every kind of face: two quads, two triangles and a pentagon, in z = 0.
// Flat, so every level is flat and a point is exactly where its anchor puts it.
Mesh flatMixedMesh() {
    Mesh mesh;
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            mesh.positions.push_back({static_cast<float>(x), static_cast<float>(y), 0.0f});
        }
    }
    mesh.positions.push_back({2.0f, 1.5f, 0.0f}); // 9: on the edge 5-8, for the pentagon
    mesh.addFace({0, 1, 4, 3});
    mesh.addFace({1, 2, 5});
    mesh.addFace({1, 5, 4});
    mesh.addFace({3, 4, 7, 6});
    mesh.addFace({4, 5, 9, 8, 7});
    return mesh;
}

// A random point on a random fan triangle of level `level`, as a hit gives it.
struct Hit {
    uint32_t face = 0;
    std::array<uint32_t, 3> triangle{};
    Vec3 barycentric;
    Vec3 point;
};
Hit randomHit(const Mesh& level, std::mt19937& rng) {
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    Hit hit;
    hit.face = static_cast<uint32_t>(rng() % level.faceCount());
    const std::span<const uint32_t> v = level.faceVertices(hit.face);
    const std::size_t k = 1 + rng() % (v.size() - 2);
    hit.triangle = {v[0], v[k], v[k + 1]};
    float b = unit(rng);
    float c = unit(rng);
    if (b + c > 1.0f) {
        b = 1.0f - b;
        c = 1.0f - c;
    }
    hit.barycentric = {1.0f - b - c, b, c};
    hit.point = level.positions[hit.triangle[0]] * hit.barycentric.x +
                level.positions[hit.triangle[1]] * hit.barycentric.y +
                level.positions[hit.triangle[2]] * hit.barycentric.z;
    return hit;
}

MultiresMesh withLevels(Mesh base, std::size_t levels) {
    MultiresMesh mesh(std::move(base));
    for (std::size_t k = 0; k < levels; ++k) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
    return mesh;
}

} // namespace

TEST_CASE("A guide point anchored on any level of a flat mesh is found again exactly on its level and "
          "within a tenth of a base face on the others",
          "[guides]") {
    const MultiresMesh mesh = withLevels(flatMixedMesh(), 3);
    std::mt19937 rng(11);
    for (std::size_t level = 0; level < mesh.levelCount(); ++level) {
        for (int i = 0; i < 200; ++i) {
            const Hit hit = randomHit(mesh.level(level), rng);
            const std::optional<SurfaceAnchor> anchor =
                anchorAt(mesh, level, hit.face, hit.triangle, hit.barycentric);
            REQUIRE(anchor);
            CHECK(anchor->s >= 0.0f);
            CHECK(anchor->s <= 1.0f);
            CHECK(anchor->t >= 0.0f);
            CHECK(anchor->t <= 1.0f);
            for (std::size_t other = 0; other < mesh.levelCount(); ++other) {
                const std::optional<AnchorPoint> found = evaluateAnchor(mesh, other, *anchor);
                REQUIRE(found);
                INFO("drawn on level " << level << ", read on level " << other);
                // A level's (s, t) is its own bilinear quad's; subdivision moves the quads'
                // corners within the plane, so another level finds the spot a little apart.
                CHECK(length(found->position - hit.point) < (other == level ? 2e-5f : 0.1f));
                CHECK(std::abs(found->normal.z) > 0.999f);
            }
        }
    }
}

TEST_CASE("A guide point anchored on a curved level stays on the surface of the levels above and below",
          "[guides]") {
    const MultiresMesh mesh = withLevels(makeTestHead(6), 3);
    std::mt19937 rng(5);
    for (int i = 0; i < 200; ++i) {
        const Hit hit = randomHit(mesh.level(2), rng);
        const std::optional<SurfaceAnchor> anchor =
            anchorAt(mesh, 2, hit.face, hit.triangle, hit.barycentric);
        REQUIRE(anchor);
        // On its own level: the quad's bilinear point, within its bend of the fan triangle's.
        const std::optional<AnchorPoint> same = evaluateAnchor(mesh, 2, *anchor);
        REQUIRE(same);
        CHECK(length(same->position - hit.point) < 2e-3f);
        // A level up and down: the same spot of the smoothed surface, within a face's size.
        for (const std::size_t other : {std::size_t{1}, std::size_t{3}}) {
            const std::optional<AnchorPoint> moved = evaluateAnchor(mesh, other, *anchor);
            REQUIRE(moved);
            CHECK(length(moved->position - hit.point) < 0.02f);
            CHECK(dot(moved->normal, normalize(hit.point)) > 0.5f); // facing out
        }
    }
}

TEST_CASE("A guide point moves with the surface when the level under it is sculpted", "[guides]") {
    MultiresMesh mesh = withLevels(makeQuadSphere(4), 2);
    std::mt19937 rng(3);
    const Hit hit = randomHit(mesh.level(2), rng);
    const SurfaceAnchor anchor = *anchorAt(mesh, 2, hit.face, hit.triangle, hit.barycentric);
    // Push every vertex of level 2 out by 0.1 along its direction from the centre.
    const Mesh& level = mesh.level(2);
    std::vector<uint32_t> vertices(level.vertexCount());
    std::vector<Vec3> positions(level.vertexCount());
    for (uint32_t v = 0; v < level.vertexCount(); ++v) {
        vertices[v] = v;
        positions[v] = level.positions[v] * 1.1f;
    }
    REQUIRE(mesh.setPositions(2, vertices, positions));
    const std::optional<AnchorPoint> moved = evaluateAnchor(mesh, 2, anchor);
    REQUIRE(moved);
    CHECK(length(moved->position - hit.point * 1.1f) < 1e-4f);
}

TEST_CASE("Guide curves belong to the base they were anchored on", "[guides]") {
    const Mesh sphere = makeQuadSphere(3);
    Mesh other = sphere;
    std::swap(other.corners[0], other.corners[1]); // the same counts, other faces
    GuideCurves guides;
    CHECK(guides.matches(other)); // an empty set matches any base
    guides.curves.push_back(GuideCurve{{SurfaceAnchor{0, 0, 0.5f, 0.5f}, SurfaceAnchor{1, 2, 0.1f, 0.9f}}});
    guides.baseTopology = topologyHash(sphere);
    CHECK(guides.baseTopology != 0);
    CHECK(guides.matches(sphere));
    CHECK_FALSE(guides.matches(other));
    CHECK(guides.pointCount() == 2);

    Mesh moved = sphere; // positions do not count: sculpting keeps the anchors
    moved.positions[0] = moved.positions[0] * 2.0f;
    CHECK(guides.matches(moved));

    const MultiresMesh mesh(other);
    CHECK(guidePolylines(guides, mesh, 0).empty()); // not this base's: nothing to draw or use
    const MultiresMesh own(sphere);
    const std::vector<std::vector<Vec3>> lines = guidePolylines(guides, own, 0);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].size() == 2);
}

TEST_CASE("Drawing, erasing and clearing guide curves are undone and redone exactly", "[guides]") {
    GuideCurves guides;
    UndoStack history;
    GuideCurves one;
    one.baseTopology = 42;
    one.curves.push_back(GuideCurve{{SurfaceAnchor{0, 0, 0.2f, 0.3f}, SurfaceAnchor{0, 1, 0.4f, 0.5f}}});
    GuideCurves two = one;
    two.curves.push_back(GuideCurve{{SurfaceAnchor{2, 0, 0.0f, 1.0f}, SurfaceAnchor{3, 3, 1.0f, 0.0f}}});

    REQUIRE(history.execute(std::make_unique<GuideCurvesCommand>(guides, guides, one, kDrawGuideCurveLabel)));
    REQUIRE(history.execute(std::make_unique<GuideCurvesCommand>(guides, one, two, kDrawGuideCurveLabel)));
    REQUIRE(history.execute(
        std::make_unique<GuideCurvesCommand>(guides, two, GuideCurves{}, kClearGuideCurvesLabel)));
    CHECK(guides.empty());
    REQUIRE(history.undo());
    CHECK(guides == two);
    REQUIRE(history.undo());
    CHECK(guides == one);
    REQUIRE(history.redo());
    CHECK(guides == two);
    CHECK(history.command(0).byteSize() > sizeof(GuideCurvesCommand));
    std::vector<MeshChange> changes;
    history.command(0).collectChanges(changes);
    CHECK(changes.empty()); // no mesh changes
}
