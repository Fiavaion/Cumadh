// The world-space stroke pipeline (sculpt/stroke_engine.h, ARCHITECTURE §3) and the first
// brushes (sculpt/ops/, MUDBOX_PARITY §3): what a stroke does to a mesh.

#include "sculpt/stroke_engine.h"

#include "core/mesh/adjacency.h"
#include "core/mesh/normals.h"
#include "core/scene/navigation.h"
#include "core/undo/layer_commands.h"
#include "core/undo/stroke_delta.h"
#include "core/undo/undo_stack.h"
#include "sculpt/dab_region.h"
#include "sculpt/ops/brush_op.h"
#include "sculpt/stroke_fixture.h"
#include "sculpt_test_support.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;

namespace {

StrokeSettings settingsFor(BrushKind kind, bool invert = false) {
    StrokeSettings settings;
    settings.brush = kind;
    settings.preset = defaultBrushPreset(kind);
    settings.invert = invert;
    return settings;
}

std::unique_ptr<StrokeDelta> stroke(MultiresMesh& mesh, const StrokeSettings& settings,
                                    const std::vector<input::PointerSample>& samples,
                                    StrokeStats* stats = nullptr) {
    StrokeEngine engine(mesh, settings, sphereCamera());
    REQUIRE(engine.begin());
    for (const input::PointerSample& sample : samples) {
        engine.add(sample, kViewport);
    }
    std::unique_ptr<StrokeDelta> delta = engine.finish("test");
    if (stats != nullptr) {
        *stats = engine.stats();
    }
    return delta;
}

bool sameBits(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0;
}

// A small sculpt stroke across the sphere's visible side.
std::vector<input::PointerSample> shortStroke() {
    return curvedStroke(Vec2{360.0f, 280.0f}, Vec2{400.0f, 250.0f}, Vec2{440.0f, 300.0f}, 30);
}

} // namespace

TEST_CASE("Each brush has its MUDBOX_PARITY section 3 defaults and an operator of its kind",
          "[sculpt][brush]") {
    const BrushPreset sculpt = defaultBrushPreset(BrushKind::Sculpt);
    CHECK(sculpt.size == 15.0f); // §3 table: Sculpt, Default Size 15, Strength 25
    CHECK(sculpt.strength == 25.0f);
    CHECK(defaultBrushPreset(BrushKind::Grab).strength == 100.0f);
    for (std::size_t k = 0; k < kBrushKindCount; ++k) {
        const auto kind = static_cast<BrushKind>(k);
        CHECK(makeBrushOp(kind)->kind() == kind);
        CHECK(brushKindFromId(brushId(kind)) == kind);
    }
    CHECK(makeBrushOp(BrushKind::Grab)->latchesVertices());
    CHECK_FALSE(makeBrushOp(BrushKind::Sculpt)->latchesVertices());
    CHECK(makeBrushOp(BrushKind::Smooth)->needsNeighbours());
    CHECK(makeBrushOp(BrushKind::Smear)->latchesVertices());
    CHECK(makeBrushOp(BrushKind::Flatten)->locksPlane());
    CHECK(makeBrushOp(BrushKind::Imprint)->pressesOnce());
    CHECK(makeBrushOp(BrushKind::Spray)->scatterCount() > 0);
    CHECK(makeBrushOp(BrushKind::Bulge)->needsVertexNormals());
    CHECK(brushKindFromId("freeze") == BrushKind::Freeze); // M3, ADR-014
}

TEST_CASE("A brush's screen radius becomes world units at the hit's depth", "[sculpt][stroke]") {
    Camera camera = sphereCamera();
    const float atFocus = camera.worldUnitsPerPixel(600.0f);
    CHECK(worldUnitsPerPixelAt(camera, camera.focus, 600.0f) == Catch::Approx(atFocus).epsilon(1e-5));
    const Vec3 nearer = camera.eye() + camera.forward() * (camera.distance * 0.5f);
    CHECK(worldUnitsPerPixelAt(camera, nearer, 600.0f) == Catch::Approx(atFocus * 0.5f).epsilon(1e-5));
    camera.projection = ProjectionMode::Orthographic;
    CHECK(worldUnitsPerPixelAt(camera, nearer, 600.0f) == atFocus);
}

TEST_CASE("The dab region's normal and neighbour means match the mesh's adjacency", "[sculpt][stroke]") {
    MultiresMesh mesh = goldenSphere(2);
    const Mesh& level = mesh.active();
    std::vector<GatherHit> hits;
    mesh.gather(level.positions[100], 0.08f, hits);
    REQUIRE(hits.size() > 20);
    std::vector<uint32_t> vertices;
    for (const GatherHit& hit : hits) {
        vertices.push_back(hit.vertex);
    }
    DabRegion region;
    region.scan(level, *mesh.levelBvh(mesh.activeLevel()), vertices, true);

    Mesh withAdjacency = level;
    withAdjacency.rebuildAdjacency();
    std::set<uint32_t> faces;
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        Vec3 sum;
        const auto around = withAdjacency.adjacency.verticesAroundVertex(vertices[i]);
        for (const uint32_t n : around) {
            sum += level.positions[n];
        }
        const Vec3 mean = sum / static_cast<float>(around.size());
        INFO("vertex " << vertices[i]);
        CHECK(length(region.neighbourMean()[i] - mean) < 1e-6f); // a closed mesh: each edge twice
        for (const uint32_t f : withAdjacency.adjacency.facesAroundVertex(vertices[i])) {
            faces.insert(f);
        }
    }
    Vec3 normal;
    for (const uint32_t f : faces) {
        normal += polygonNormalTimesTwoArea(level, f);
    }
    CHECK(length(region.averageNormal() - normalize(normal)) < 1e-5f);

    // Scratch arrays are cleared: the same scan again gives the same bits.
    const Vec3 first = region.averageNormal();
    const std::vector<Vec3> means(region.neighbourMean().begin(), region.neighbourMean().end());
    region.scan(level, *mesh.levelBvh(mesh.activeLevel()), vertices, true);
    const Vec3 second = region.averageNormal();
    CHECK(std::memcmp(&first, &second, sizeof(Vec3)) == 0);
    CHECK(std::equal(means.begin(), means.end(), region.neighbourMean().begin(),
                     [](Vec3 a, Vec3 b) { return std::memcmp(&a, &b, sizeof(Vec3)) == 0; }));
}

TEST_CASE("Sculpt raises the surface under the stroke; Ctrl digs in", "[sculpt][brush]") {
    const MultiresMesh start = goldenSphere(2);
    MultiresMesh raised = start;
    MultiresMesh dug = start;
    StrokeStats stats;
    REQUIRE(stroke(raised, settingsFor(BrushKind::Sculpt), shortStroke(), &stats) != nullptr);
    REQUIRE(stroke(dug, settingsFor(BrushKind::Sculpt, true), shortStroke()) != nullptr);
    CHECK(stats.hits > 10);

    // Radial motion (the sphere's outward normal is the position): out for Sculpt, in
    // for the inverted stroke, by about the same amount.
    double out = 0.0;
    double in = 0.0;
    const std::vector<Vec3>& before = start.active().positions;
    for (std::size_t v = 0; v < before.size(); ++v) {
        out += dot(raised.active().positions[v] - before[v], before[v]);
        in += dot(dug.active().positions[v] - before[v], before[v]);
    }
    CHECK(out > 0.0);
    CHECK(in < 0.0);
    CHECK(-in == Catch::Approx(out).epsilon(0.05));
}

TEST_CASE("Smooth relaxes a sculpted ridge toward its neighbours", "[sculpt][brush]") {
    MultiresMesh mesh = goldenSphere(2);
    REQUIRE(stroke(mesh, settingsFor(BrushKind::Sculpt), shortStroke()) != nullptr);
    const std::vector<Vec3> ridge = mesh.active().positions;
    MultiresMesh reference = goldenSphere(2);

    REQUIRE(stroke(mesh, settingsFor(BrushKind::Smooth), shortStroke()) != nullptr);
    // The height above the unsculpted sphere shrinks under the stroke.
    double heightBefore = 0.0;
    double heightAfter = 0.0;
    for (std::size_t v = 0; v < ridge.size(); ++v) {
        const Vec3 base = reference.active().positions[v];
        heightBefore += std::fabs(dot(ridge[v] - base, base));
        heightAfter += std::fabs(dot(mesh.active().positions[v] - base, base));
    }
    CHECK(heightAfter < 0.8 * heightBefore);
}

TEST_CASE("Grab latches its vertices at the first hit and moves them with the cursor", "[sculpt][brush]") {
    MultiresMesh mesh = goldenSphere(2);
    const std::vector<Vec3> before = mesh.active().positions;
    const Camera camera = sphereCamera();
    // Press on the sphere, then drag far off it: every dab after the first misses the
    // surface, and a Grab stroke still moves the latched set.
    std::vector<input::PointerSample> samples;
    for (int i = 0; i <= 40; ++i) {
        samples.push_back(penAt(0.005 * i, Vec2{400.0f + 8.0f * i, 300.0f - 2.0f * i}, 1.0f));
    }
    StrokeStats stats;
    std::unique_ptr<StrokeDelta> delta = stroke(mesh, settingsFor(BrushKind::Grab), samples, &stats);
    REQUIRE(delta != nullptr);
    CHECK(stats.hits == stats.dabs); // latched dabs all apply

    // The moved set is what the first dab gathered.
    const std::optional<RayHit> hit = [&] {
        MultiresMesh fresh = goldenSphere(2);
        return fresh.raycast(rayThroughPixel(camera, Vec2{400.0f, 300.0f}, kViewport));
    }();
    REQUIRE(hit);
    const float radius =
        defaultBrushPreset(BrushKind::Grab).size * worldUnitsPerPixelAt(camera, hit->point, kViewport.y);
    std::vector<GatherHit> latched;
    MultiresMesh fresh = goldenSphere(2);
    fresh.gather(hit->point, radius, latched);
    std::set<uint32_t> expected;
    for (const GatherHit& g : latched) {
        expected.insert(g.vertex);
    }
    const std::set<uint32_t> moved(delta->vertices().begin(), delta->vertices().end());
    CHECK(moved == expected);

    // The vertex nearest the press point followed the cursor across the view plane.
    const auto nearest =
        std::min_element(latched.begin(), latched.end(),
                         [](const GatherHit& a, const GatherHit& b) { return a.distance < b.distance; });
    const Ray end = rayThroughPixel(camera, samples.back().position, kViewport);
    const float t = dot(hit->point - end.origin, camera.forward()) / dot(end.direction, camera.forward());
    const Vec3 cursorOffset = end.origin + end.direction * t - hit->point;
    const Vec3 vertexOffset = mesh.active().positions[nearest->vertex] - before[nearest->vertex];
    CHECK(length(vertexOffset - cursorOffset) < 0.1f * length(cursorOffset));
    CHECK(length(cursorOffset) > 0.5f);
}

TEST_CASE("A stroke off the surface moves nothing and records nothing", "[sculpt][stroke]") {
    MultiresMesh mesh = goldenSphere(1);
    const std::vector<Vec3> before = mesh.active().positions;
    const auto corner = curvedStroke(Vec2{5.0f, 5.0f}, Vec2{40.0f, 10.0f}, Vec2{60.0f, 40.0f}, 20);
    for (std::size_t k = 0; k < kBrushKindCount; ++k) {
        if (static_cast<BrushKind>(k) != BrushKind::Freeze) { // the engine refuses Freeze
            CHECK(stroke(mesh, settingsFor(static_cast<BrushKind>(k)), corner) == nullptr);
        }
    }
    CHECK(sameBits(mesh.active().positions, before));
}

TEST_CASE("Strokes are deterministic and undo restores the level bit-exactly", "[sculpt][stroke]") {
    for (std::size_t k = 0; k < kBrushKindCount; ++k) {
        const auto kind = static_cast<BrushKind>(k);
        INFO(brushId(kind));
        if (kind == BrushKind::Freeze) {
            continue; // it paints the mask, not positions (freeze_test.cpp)
        }
        MultiresMesh a = goldenSphere(2);
        if (kind == BrushKind::Fill) {
            // Fill only raises what lies below the dab's plane, and on a convex sphere
            // nothing does: dig a groove for it first.
            REQUIRE(stroke(a, settingsFor(BrushKind::Sculpt, true), shortStroke()) != nullptr);
        }
        MultiresMesh b = a;
        const std::vector<Vec3> before = a.active().positions;
        std::unique_ptr<StrokeDelta> delta = stroke(a, settingsFor(kind), shortStroke());
        REQUIRE(delta != nullptr);
        REQUIRE(stroke(b, settingsFor(kind), shortStroke()) != nullptr);
        CHECK(sameBits(a.active().positions, b.active().positions));
        CHECK_FALSE(sameBits(a.active().positions, before));
        delta->undo();
        CHECK(sameBits(a.active().positions, before));
    }
}

// MUDBOX_PARITY §7 sculpt layers (ADR-013): a stroke with a layer writes that layer's
// offsets and leaves the base detail alone, lands exactly where the same stroke without
// layers does, and a locked layer refuses the stroke before anything moves.
TEST_CASE("A stroke into a sculpt layer writes the layer, not the base detail; a locked layer refuses it",
          "[sculpt][stroke][layers]") {
    const MultiresMesh start = goldenSphere(2);
    MultiresMesh plain = start;
    MultiresMesh layered = start;
    UndoStack history;
    auto add = std::make_unique<AddLayerCommand>(layered, 2, "Layer 1");
    AddLayerCommand* added = add.get();
    REQUIRE(history.execute(std::move(add)));
    StrokeSettings settings = settingsFor(BrushKind::Sculpt);
    REQUIRE(stroke(plain, settings, shortStroke()) != nullptr);
    settings.layer = added->id();
    std::unique_ptr<StrokeDelta> delta = stroke(layered, settings, shortStroke());
    REQUIRE(delta != nullptr);
    CHECK(delta->layer() == added->id());

    const MultiresLevel& level = layered.levelData(2);
    CHECK(level.detail == start.levelData(2).detail);
    CHECK_FALSE(level.layers.find(added->id())->offsets.nonZeroVertices().empty());
    float largest = 0.0f;
    for (std::size_t v = 0; v < level.mesh->positions.size(); ++v) {
        largest = std::max(largest, length(level.mesh->positions[v] - plain.active().positions[v]));
    }
    CHECK(largest < 1e-6f); // the same stroke, through a layer at opacity 1
    delta->undo();
    CHECK(sameBits(layered.active().positions, start.active().positions));

    REQUIRE(history.execute(LayerPropertyCommand::locked(layered, 2, added->id(), true)));
    StrokeEngine refused(layered, settings, sphereCamera());
    CHECK_FALSE(refused.begin());
}

TEST_CASE("A stroke on a mesh without faces moves and records nothing", "[sculpt][stroke]") {
    MultiresMesh empty;
    StrokeEngine engine(empty, settingsFor(BrushKind::Sculpt), sphereCamera());
    REQUIRE(engine.begin()); // its (empty) BVH exists
    engine.add(penAt(0.0, Vec2{400.0f, 300.0f}, 1.0f), kViewport);
    CHECK(engine.finish("test") == nullptr);
    CHECK(engine.stats().hits == 0);
}
