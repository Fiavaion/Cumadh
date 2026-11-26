// The freeze mask under brushes (PRD M3 must "Frozen vertices move 0.0 under any brush";
// "freeze affects all brushes"; ARCHITECTURE §2.3; MUDBOX_PARITY §3 Freeze row and §7;
// ADR-014): every brush with and without symmetry and with and without a sculpt layer,
// partial freeze, the Freeze brush's four modes, its mirror and its undo.

#include "../core/mesh/mirror_test_meshes.h"
#include "../core/undo/undo_test_support.h"
#include "core/mesh/topological_mirror.h"
#include "core/multires/mirror_levels.h"
#include "core/scene/navigation.h"
#include "core/undo/freeze_commands.h"
#include "core/undo/layer_commands.h"
#include "core/undo/stroke_delta.h"
#include "core/undo/undo_stack.h"
#include "sculpt/freeze_stroke.h"
#include "sculpt/frozen_filter.h"
#include "sculpt/stroke_engine.h"
#include "sculpt_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;

namespace {

StrokeSettings settingsFor(BrushKind kind, SymmetryMode mode = SymmetryMode::Off) {
    StrokeSettings settings;
    settings.brush = kind;
    settings.preset = defaultBrushPreset(kind);
    settings.symmetry.mode = mode;
    settings.symmetry.plane = MirrorPlane{Vec3{}, SymmetryAxis::X};
    return settings;
}

// Runs a stroke the way the stroke worker does: the Freeze brush through a FreezeStroke,
// every other brush through a StrokeEngine. The undo record, or null.
std::unique_ptr<Command> runStroke(MultiresMesh& mesh, const StrokeSettings& settings,
                                   const std::vector<input::PointerSample>& samples) {
    if (settings.brush == BrushKind::Freeze) {
        FreezeStroke stroke(mesh, settings, sphereCamera());
        REQUIRE(stroke.begin());
        for (const input::PointerSample& sample : samples) {
            stroke.add(sample, kViewport);
        }
        return stroke.finish("freeze");
    }
    StrokeEngine engine(mesh, settings, sphereCamera());
    REQUIRE(engine.begin());
    for (const input::PointerSample& sample : samples) {
        engine.add(sample, kViewport);
    }
    return engine.finish("test");
}

// It starts in the middle of the sphere, on the line between the frozen (right) and the
// free (left) half, so Grab and Smear latch both; it swings about 50 px into the free half
// and ends 80 px into the frozen one. `down` shifts it.
std::vector<input::PointerSample> crossingStroke(float down = 0.0f) {
    return curvedStroke(Vec2{400.0f, 300.0f + down}, Vec2{260.0f, 330.0f + down}, Vec2{480.0f, 260.0f + down},
                        50);
}

// The vertices of the active level right of the vertical plane through the point under
// the middle of the viewport, as the camera sees it: half of the sphere's visible side.
std::vector<uint32_t> rightHalf(const MultiresMesh& mesh) {
    const Camera camera = sphereCamera();
    const std::optional<RayHit> hit = mesh.raycast(rayThroughPixel(camera, Vec2{400.0f, 300.0f}, kViewport));
    REQUIRE(hit.has_value());
    std::vector<uint32_t> vertices;
    const Mesh& level = mesh.active();
    for (uint32_t v = 0; v < level.positions.size(); ++v) {
        if (dot(level.positions[v] - hit->point, camera.right()) > 0.0f) {
            vertices.push_back(v);
        }
    }
    return vertices;
}

void freezeAll(MultiresMesh& mesh, const std::vector<uint32_t>& vertices, float value) {
    REQUIRE(mesh.setFreeze(mesh.activeLevel(), vertices, std::vector<float>(vertices.size(), value)));
}

bool sameVertex(const Vec3& a, const Vec3& b) { return std::memcmp(&a, &b, sizeof(Vec3)) == 0; }

std::shared_ptr<LevelMirrors> topologyOf(const MultiresMesh& mesh) {
    const MirrorResult result = detectCentreEdge(mesh.base(), 0);
    INFO(result.error);
    REQUIRE(result.ok());
    return std::make_shared<LevelMirrors>(mesh.base(), result.map);
}

// The relief every brush is tried on: the level-2 sphere with a Sculpt ridge and a
// groove across the stroke's path (Fill raises only what lies below the dab's plane,
// LESSON-TEST-015; the relief brushes need relief to reshape).
MultiresMesh reliefSphere() {
    MultiresMesh mesh = goldenSphere(2);
    REQUIRE(runStroke(mesh, settingsFor(BrushKind::Sculpt), crossingStroke()) != nullptr);
    StrokeSettings groove = settingsFor(BrushKind::Sculpt);
    groove.invert = true;
    REQUIRE(runStroke(mesh, groove, crossingStroke(12.0f)) != nullptr);
    return mesh;
}

} // namespace

// PRD M3 must, for every brush (the 17 sculpt brushes and Freeze), without symmetry, with
// World X and with Topological, into the base detail and into a sculpt layer: the right
// half of the visible side frozen fully, a stroke across both halves. Frozen vertices
// keep every bit of their position, base detail and layer offset; the same stroke without
// the mask moves some of them (so the check is not vacuous) and the stroke with it still
// moves free vertices.
TEST_CASE("Frozen vertices move exactly 0.0 under every brush with and without symmetry and layers",
          "[sculpt][freeze]") {
    const MultiresMesh relief = reliefSphere();
    const std::vector<uint32_t> frozen = rightHalf(relief);
    REQUIRE(frozen.size() > 1000);
    const std::shared_ptr<LevelMirrors> topology = topologyOf(relief);
    std::vector<uint8_t> isFrozen(relief.active().positions.size(), 0);
    for (const uint32_t v : frozen) {
        isFrozen[v] = 1;
    }
    const std::size_t level = relief.activeLevel();
    int runs = 0;
    for (std::size_t k = 0; k < kBrushKindCount; ++k) {
        const auto kind = static_cast<BrushKind>(k);
        for (const SymmetryMode mode : {SymmetryMode::Off, SymmetryMode::World, SymmetryMode::Topological}) {
            for (const bool withLayer : {false, true}) {
                INFO("brush " << brushId(kind) << " symmetry " << symmetryModeId(mode) << " layer "
                              << withLayer);
                StrokeSettings settings = settingsFor(kind, mode);
                settings.symmetry.topology = topology;
                MultiresMesh plain = relief;
                MultiresMesh masked = relief;
                if (withLayer) {
                    for (MultiresMesh* mesh : {&plain, &masked}) {
                        AddLayerCommand add(*mesh, level, "Layer 1");
                        REQUIRE(add.redo());
                        settings.layer = add.id();
                    }
                }
                freezeAll(masked, frozen, 1.0f);
                const std::vector<Vec3> before = relief.active().positions;
                runStroke(plain, settings, crossingStroke());
                const std::unique_ptr<Command> record = runStroke(masked, settings, crossingStroke());
                // Frozen vertices are left out of the write, so out of the undo record too
                // (frozen_filter.h): a weight of 0 alone would still record and rewrite them.
                if (const auto* delta = dynamic_cast<const StrokeDelta*>(record.get())) {
                    for (const uint32_t v : delta->vertices()) {
                        INFO("recorded vertex " << v);
                        REQUIRE(isFrozen[v] == 0);
                    }
                }

                std::size_t frozenMovedWithout = 0;
                std::size_t freeMoved = 0;
                const MultiresLevel& data = masked.levelData(level);
                const MultiresLevel& start = relief.levelData(level);
                for (uint32_t v = 0; v < before.size(); ++v) {
                    const bool moved = !sameVertex(masked.active().positions[v], before[v]);
                    if (isFrozen[v] != 0) {
                        INFO("frozen vertex " << v);
                        REQUIRE_FALSE(moved);
                        REQUIRE(sameVertex(data.detail[v], start.detail[v]));
                        if (withLayer) {
                            REQUIRE_FALSE(isNonZero(data.layers.layers.front().offsets.at(v)));
                        }
                        frozenMovedWithout += sameVertex(plain.active().positions[v], before[v]) ? 0 : 1;
                    } else {
                        freeMoved += moved ? 1 : 0;
                    }
                }
                if (kind == BrushKind::Freeze) {
                    // It paints the mask and moves nothing at all.
                    CHECK(freeMoved == 0);
                    CHECK(frozenMovedWithout == 0);
                } else {
                    CHECK(frozenMovedWithout > 0); // the stroke reaches the frozen half
                    CHECK(freeMoved > 0);          // and still works on the free one
                }
                ++runs;
            }
        }
    }
    CHECK(runs == static_cast<int>(kBrushKindCount) * 3 * 2);
}

// ARCHITECTURE §2.3: weight x (1 - freeze). One dab (a click), so the brush's region and
// normal are those of the untouched sphere both times and the motion is linear in the
// weight: with a mask of 0.25 on the +X side and 0.5 on the other, every vertex moves by
// 0.75 or 0.5 of what it moves without, with symmetry too (each copy by its own vertices'
// mask; a topological partner by its own, not its source's).
TEST_CASE("A partial freeze scales the motion by one minus the mask", "[sculpt][freeze]") {
    const std::vector<input::PointerSample> click{penAt(0.0, Vec2{400.0f, 300.0f}, 1.0f)};
    const MultiresMesh sphere = goldenSphere(2);
    const std::shared_ptr<LevelMirrors> topology = topologyOf(sphere);
    for (const BrushKind kind : {BrushKind::Sculpt, BrushKind::Grab, BrushKind::Imprint}) {
        for (const SymmetryMode mode : {SymmetryMode::Off, SymmetryMode::World, SymmetryMode::Topological}) {
            INFO("brush " << brushId(kind) << " symmetry " << symmetryModeId(mode));
            MultiresMesh plain = sphere;
            MultiresMesh masked = plain;
            std::vector<uint32_t> plus;
            std::vector<uint32_t> minus;
            for (uint32_t v = 0; v < masked.active().positions.size(); ++v) {
                (masked.active().positions[v].x > 0.0f ? plus : minus).push_back(v);
            }
            freezeAll(masked, plus, 0.25f);
            freezeAll(masked, minus, 0.5f);
            const std::vector<Vec3> before = plain.active().positions;
            std::vector<input::PointerSample> samples = click;
            if (kind == BrushKind::Grab) { // press, then pull to the right
                samples.push_back(penAt(0.01, Vec2{430.0f, 300.0f}, 1.0f));
            }
            StrokeSettings settings = settingsFor(kind, mode);
            settings.symmetry.topology = topology;
            settings.preset.size = 40.0f; // a few hundred vertices of the level-2 sphere
            runStroke(plain, settings, samples);
            runStroke(masked, settings, samples);
            std::size_t compared = 0;
            float worst = 0.0f;
            float largest = 0.0f;
            for (uint32_t v = 0; v < before.size(); ++v) {
                largest = std::max(largest, length(plain.active().positions[v] - before[v]));
            }
            // Vertices that move at least 1 % of the most (at the falloff's rim a motion of a
            // few ulps has a large relative error and says nothing about the rule).
            for (uint32_t v = 0; v < before.size(); ++v) {
                const Vec3 full = plain.active().positions[v] - before[v];
                const Vec3 scaled = masked.active().positions[v] - before[v];
                if (length(full) > 0.01f * largest) {
                    const float factor = 1.0f - freezeAt(masked.active(), v);
                    worst = std::max(worst, length(scaled - full * factor) / length(full));
                    ++compared;
                }
            }
            CHECK(compared > 30);
            CHECK(worst < 2e-3f); // the unmasked run moves 0.25 or 0.5 more: off by 50 % or more
        }
    }
}

TEST_CASE("The Freeze brush paints erases smooths and inverts the mask", "[sculpt][freeze]") {
    using Mode = FreezeStroke::Mode;
    StrokeSettings settings = settingsFor(BrushKind::Freeze);
    CHECK(FreezeStroke::modeFor(settings) == Mode::Paint);
    settings.invert = true; // Ctrl
    CHECK(FreezeStroke::modeFor(settings) == Mode::Erase);
    settings.smooth = true; // Ctrl+Shift
    CHECK(FreezeStroke::modeFor(settings) == Mode::Invert);
    settings.invert = false; // Shift
    CHECK(FreezeStroke::modeFor(settings) == Mode::Smooth);

    CHECK(FreezeStroke::update(Mode::Paint, 0.0f, 1.0f, 0.0f) == 1.0f);
    CHECK(FreezeStroke::update(Mode::Paint, 0.5f, 0.5f, 0.0f) == 0.75f);
    CHECK(FreezeStroke::update(Mode::Erase, 0.5f, 0.5f, 0.0f) == 0.25f);
    CHECK(FreezeStroke::update(Mode::Smooth, 1.0f, 0.5f, 0.0f) == 0.5f);
    CHECK(FreezeStroke::update(Mode::Invert, 0.25f, 1.0f, 0.0f) == 0.75f);
    // A value painted to within kFreezeSnap of 1 is exactly 1: frozen means exactly 1.
    CHECK(FreezeStroke::update(Mode::Paint, 0.9995f, 0.5f, 0.0f) == 1.0f);
    CHECK(FreezeStroke::update(Mode::Erase, 1e-3f, 0.1f, 0.0f) == 0.0f);

    MultiresMesh mesh = goldenSphere(2);
    const std::vector<Vec3> positions = mesh.active().positions;
    const auto stroke = curvedStroke(Vec2{360.0f, 300.0f}, Vec2{400.0f, 280.0f}, Vec2{440.0f, 300.0f}, 30);
    StrokeSettings paint = settingsFor(BrushKind::Freeze);
    paint.preset.size = 40.0f;
    REQUIRE(runStroke(mesh, paint, stroke) != nullptr);
    const Mesh& level = mesh.active();
    REQUIRE(level.freeze.size() == level.positions.size());
    const auto count = [&level](auto predicate) {
        return std::count_if(level.freeze.begin(), level.freeze.end(), predicate);
    };
    const auto full = count([](float f) { return f == 1.0f; });
    const auto partial = count([](float f) { return f > 0.0f && f < 1.0f; });
    CHECK(full > 10);    // Strength 100: the brush's centre line freezes fully
    CHECK(partial > 10); // the falloff leaves a soft edge
    CHECK(count([](float f) { return f < 0.0f || f > 1.0f; }) == 0);
    CHECK(undo_test::sameBits(level.positions, positions)); // nothing moved

    StrokeSettings smooth = paint;
    smooth.smooth = true;
    REQUIRE(runStroke(mesh, smooth, stroke) != nullptr);
    CHECK(count([](float f) { return f == 1.0f; }) < full); // the edge softened inward

    StrokeSettings erase = paint;
    erase.invert = true;
    runStroke(mesh, erase, stroke);
    runStroke(mesh, erase, stroke);
    CHECK(count([](float f) { return f == 1.0f; }) == 0);
}

TEST_CASE("The Freeze brush mirrors the mask with World X symmetry", "[sculpt][freeze][symmetry]") {
    MultiresMesh mesh = goldenSphere(2);
    const std::vector<uint32_t> pair = cumadh::test::geometricMirror(mesh.active().positions, 0, 1e-4f);
    const auto offCentre = curvedStroke(Vec2{470.0f, 260.0f}, Vec2{500.0f, 300.0f}, Vec2{480.0f, 350.0f}, 30);
    StrokeSettings settings = settingsFor(BrushKind::Freeze, SymmetryMode::World);
    settings.preset.size = 40.0f;
    REQUIRE(runStroke(mesh, settings, offCentre) != nullptr);
    const Mesh& level = mesh.active();
    std::size_t frozen = 0;
    float worst = 0.0f; // the sphere is mirrored to about 1e-7, so weights differ in the last bits
    for (uint32_t v = 0; v < level.positions.size(); ++v) {
        worst = std::max(worst, std::fabs(freezeAt(level, v) - freezeAt(level, pair[v])));
        frozen += freezeAt(level, v) > 0.0f ? 1 : 0;
    }
    CHECK(worst < 1e-4f);
    CHECK(frozen > 100);
}

// ADR-010 pattern: a Freeze stroke's delta writes back exactly what was there, and redo
// what the stroke wrote; strokes after a freeze leave the frozen vertices alone, and
// undoing everything gives back the start bit for bit (the 200-stroke worker test mixes
// Freeze strokes into its random history too).
TEST_CASE("Undoing Freeze strokes and the strokes they held back is bit-exact", "[sculpt][freeze][undo]") {
    MultiresMesh mesh = goldenSphere(2);
    const MultiresMesh start = mesh;
    UndoStack stack;
    REQUIRE(stack.push(runStroke(mesh, settingsFor(BrushKind::Freeze), crossingStroke())));
    const MultiresMesh frozen = mesh;
    REQUIRE(stack.push(runStroke(mesh, settingsFor(BrushKind::Sculpt), crossingStroke())));
    StrokeSettings erase = settingsFor(BrushKind::Freeze);
    erase.invert = true;
    REQUIRE(stack.push(runStroke(mesh, erase, crossingStroke(10.0f))));
    REQUIRE(stack.push(runStroke(mesh, settingsFor(BrushKind::Grab), crossingStroke())));
    const MultiresMesh end = mesh;

    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    REQUIRE(stack.undo());
    undo_test::requireSameRaw(mesh, frozen);
    REQUIRE(stack.undo());
    undo_test::requireSameRaw(mesh, start);
    while (stack.redo()) {
    }
    undo_test::requireSameRaw(mesh, end);
}

// Mutation sample 2026-11-26: a filter that skipped the vertex after the first one left out
// passed every test (no stroke puts a weighted vertex right behind a frozen one in its order).
TEST_CASE("The write filter keeps every weighted vertex around the ones left out", "[sculpt][freeze]") {
    const std::vector<uint32_t> vertices{10, 11, 12, 13, 14};
    const std::vector<Vec3> positions{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {3, 0, 0}, {4, 0, 0}};
    const std::vector<float> weights{1.0f, 0.0f, 0.5f, 0.0f, 0.25f};
    WriteFilter filter;
    filter.keepWeighted(vertices, positions, weights);
    REQUIRE(filter.vertices().size() == 3);
    REQUIRE(filter.positions().size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(filter.vertices()[i] == 10 + 2 * i);
        CHECK(filter.positions()[i].x == static_cast<float>(2 * i));
    }
    // Nothing left out: the input is passed through.
    const std::vector<float> all(5, 1.0f);
    filter.keepWeighted(vertices, positions, all);
    CHECK(filter.vertices().data() == vertices.data());
}
