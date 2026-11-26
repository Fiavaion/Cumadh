// Stamps and stencils with symmetry, and what a masked dab leaves out of its undo record
// (MUDBOX_PARITY §3 "Mirror", §5 stamps and stencils; sculpt/dab_alpha.h,
// sculpt/symmetric_dabs.h, sculpt/freeze_stroke.h, sculpt/frozen_filter.h):
//   - a Freeze stroke with a stamp and World symmetry freezes the mirror image of its
//     primary (the stamp placed mirrored on the other side);
//   - symmetric Grab and Smear latch their weights with the stamp and the stencil;
//   - a topological partner takes the stencil at its own pixel, as a World copy does;
//   - a vertex the stencil masks out (weight exactly 0) is neither written nor recorded,
//     and undoing the stroke is still bit-exact.

#include "../core/mesh/mirror_test_meshes.h"
#include "alpha_test_support.h"
#include "core/mesh/topological_mirror.h"
#include "core/multires/mirror_levels.h"
#include "core/scene/navigation.h"
#include "core/undo/stroke_delta.h"
#include "sculpt/freeze_stroke.h"
#include "sculpt/stroke_engine.h"
#include "sculpt_test_support.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;

namespace {

constexpr Vec2 kRightOfCentre{470.0f, 300.0f}; // on the sphere's +X half

StrokeSettings settingsFor(BrushKind kind, SymmetryMode mode = SymmetryMode::Off) {
    StrokeSettings settings;
    settings.brush = kind;
    settings.preset = defaultBrushPreset(kind);
    settings.preset.stamp = StampOptions{};
    settings.preset.size = 40.0f;
    settings.symmetry.mode = mode;
    settings.symmetry.plane = MirrorPlane{Vec3{}, SymmetryAxis::X};
    return settings;
}

// The right half of the image white: at angle 0 the dab's screen-right half.
std::shared_ptr<const AlphaImage> rightHalfStamp() {
    return makeAlpha(64, 64, [](int x, int) { return x >= 32 ? 255 : 0; });
}

// A viewport-sized stencil, one image pixel per screen pixel, white where `white(x)`.
template <typename White>
StrokeStencil screenStencil(White white) {
    StrokeStencil stencil;
    stencil.image = makeAlpha(800, 600, [&](int x, int) { return white(x) ? 255 : 0; });
    stencil.options.enabled = true;
    stencil.placement.centre = Vec2{400.0f, 300.0f};
    return stencil;
}

std::shared_ptr<LevelMirrors> topologyOf(const MultiresMesh& mesh) {
    const MirrorResult result = detectCentreEdge(mesh.base(), 0);
    INFO(result.error);
    REQUIRE(result.ok());
    return std::make_shared<LevelMirrors>(mesh.base(), result.map);
}

std::unique_ptr<StrokeDelta> runStroke(MultiresMesh& mesh, const StrokeSettings& settings,
                                       const std::vector<input::PointerSample>& samples) {
    StrokeEngine engine(mesh, settings, sphereCamera());
    REQUIRE(engine.begin());
    for (const input::PointerSample& sample : samples) {
        engine.add(sample, kViewport);
    }
    return engine.finish("test");
}

// A press at `at` dragged 40 pixels up.
std::vector<input::PointerSample> dragUp(Vec2 at) {
    std::vector<input::PointerSample> drag;
    for (int i = 0; i <= 20; ++i) {
        drag.push_back(penAt(0.005 * i, at + Vec2{0.0f, -2.0f * static_cast<float>(i)}, 1.0f));
    }
    return drag;
}

bool sameBits(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0;
}

} // namespace

TEST_CASE("A stamped Freeze stroke with World symmetry freezes the mirror image of its primary",
          "[sculpt][freeze][stamp][symmetry]") {
    MultiresMesh mesh = goldenSphere(3);
    const std::vector<Vec3> before = mesh.active().positions;
    const std::vector<uint32_t> pair = cumadh::test::geometricMirror(before, 0, 1e-4f);
    StrokeSettings settings = settingsFor(BrushKind::Freeze, SymmetryMode::World);
    settings.preset.stamp.enabled = true;
    settings.preset.stamp.scale = 1.5f;
    settings.stampImage = rightHalfStamp();
    FreezeStroke stroke(mesh, settings, sphereCamera());
    REQUIRE(stroke.begin());
    stroke.add(penAt(0.0, kRightOfCentre, 1.0f), kViewport);
    stroke.finish("freeze");

    const Mesh& level = mesh.active();
    std::size_t plus = 0;
    std::size_t minus = 0;
    float asymmetry = 0.0f;
    for (uint32_t v = 0; v < level.positions.size(); ++v) {
        REQUIRE(pair[v] != cumadh::test::kUnpaired);
        if (freezeAt(level, v) > 0.0f) {
            (before[v].x > 0.0f ? plus : minus) += 1;
        }
        asymmetry = std::fmax(asymmetry, std::fabs(freezeAt(level, v) - freezeAt(level, pair[v])));
    }
    INFO(plus << " frozen on +X, " << minus << " on -X, largest asymmetry " << asymmetry);
    CHECK(plus > 10);
    CHECK(minus == plus);
    CHECK(asymmetry <= 1e-4f);
    // Only the stamp's white half froze on the primary side.
    const PixelProjection project(sphereCamera(), kViewport);
    for (uint32_t v = 0; v < level.positions.size(); ++v) {
        if (before[v].x > 0.0f && freezeAt(level, v) > 0.0f) {
            CHECK(project(before[v])->x > kRightOfCentre.x - 1.5f);
        }
    }
}

TEST_CASE("Symmetric Grab and Smear latch their weights with the stamp and the stencil",
          "[sculpt][stamp][stencil][symmetry]") {
    const BrushKind kind = GENERATE(BrushKind::Grab, BrushKind::Smear);
    const bool stamp = GENERATE(true, false);
    INFO(brushId(kind) << (stamp ? " with a stamp" : " through a stencil"));
    StrokeSettings settings = settingsFor(kind, SymmetryMode::World);
    if (stamp) { // the dab's right half
        settings.preset.stamp.enabled = true;
        settings.preset.stamp.scale = 1.5f;
        settings.stampImage = rightHalfStamp();
    } else { // white right of the press
        settings.stencil = screenStencil([](int x) { return x >= static_cast<int>(kRightOfCentre.x); });
    }
    MultiresMesh mesh = goldenSphere(3);
    const std::vector<Vec3> before = mesh.active().positions;
    runStroke(mesh, settings, dragUp(kRightOfCentre));
    const std::vector<Vec3>& after = mesh.active().positions;

    StrokeSettings plain = settings;
    plain.preset.stamp.enabled = false;
    plain.stencil = StrokeStencil{};
    MultiresMesh unmasked = goldenSphere(3);
    runStroke(unmasked, plain, dragUp(kRightOfCentre));

    const PixelProjection project(sphereCamera(), kViewport);
    std::size_t primaryMoved = 0;
    std::size_t plainPrimaryMoved = 0;
    for (std::size_t v = 0; v < before.size(); ++v) {
        if (before[v].x <= 0.0f) {
            continue; // the mirror side
        }
        plainPrimaryMoved += unmasked.active().positions[v] != before[v] ? 1 : 0;
        if (after[v] != before[v]) {
            ++primaryMoved;
            CHECK(project(before[v])->x > kRightOfCentre.x - 1.5f);
        }
    }
    INFO(primaryMoved << " moved on the primary side, " << plainPrimaryMoved << " without the mask");
    CHECK(primaryMoved > 20);
    CHECK(primaryMoved < plainPrimaryMoved * 3 / 4);
}

TEST_CASE("A topological partner takes the stencil at its own pixel, as a World copy does",
          "[sculpt][stencil][symmetry]") {
    // White left of x = 400 only: the press right of centre lies wholly under black, its
    // mirror image under white.
    const BrushKind kind = GENERATE(BrushKind::Sculpt, BrushKind::Grab);
    INFO(brushId(kind));
    MultiresMesh mesh = goldenSphere(2);
    const std::vector<Vec3> before = mesh.active().positions;
    const std::vector<uint32_t> pair = cumadh::test::geometricMirror(before, 0, 1e-4f);
    const std::shared_ptr<LevelMirrors> topology = topologyOf(mesh);
    const std::vector<input::PointerSample> samples =
        kind == BrushKind::Grab ? dragUp(kRightOfCentre) : std::vector{penAt(0.0, kRightOfCentre, 1.0f)};

    StrokeSettings world = settingsFor(kind, SymmetryMode::World);
    world.stencil = screenStencil([](int x) { return x < 400; });
    MultiresMesh byWorld = mesh;
    runStroke(byWorld, world, samples);

    StrokeSettings topological = world;
    topological.symmetry.mode = SymmetryMode::Topological;
    topological.symmetry.topology = topology;
    MultiresMesh byTopology = mesh;
    runStroke(byTopology, topological, samples);

    std::size_t plus = 0;
    std::size_t minus = 0;
    float difference = 0.0f;
    for (std::size_t v = 0; v < before.size(); ++v) {
        const Vec3 moved = byTopology.active().positions[v];
        if (moved != before[v]) {
            (before[v].x > 0.0f ? plus : minus) += 1;
        }
        difference = std::fmax(difference, length(moved - byWorld.active().positions[v]));
    }
    INFO(plus << " moved on the primary (black) side, " << minus << " on the mirror (white) side, "
              << "largest difference from World " << difference);
    CHECK(plus == 0);
    CHECK(minus > 20);
    CHECK(difference <= 1e-5f);
}

TEST_CASE("A vertex the stencil masks out is neither written nor recorded, and undo stays bit-exact",
          "[sculpt][stencil][undo]") {
    const SymmetryMode mode = GENERATE(SymmetryMode::Off, SymmetryMode::World);
    INFO("symmetry " << symmetryModeId(mode));
    // White left of the press: the dab's right half is masked out.
    StrokeSettings settings = settingsFor(BrushKind::Sculpt, mode);
    settings.stencil = screenStencil([](int x) { return x < 400; });
    const std::vector<input::PointerSample> press = {penAt(0.0, Vec2{400.0f, 300.0f}, 1.0f)};

    MultiresMesh plainMesh = goldenSphere(3);
    StrokeSettings plain = settings;
    plain.stencil = StrokeStencil{};
    const std::unique_ptr<StrokeDelta> plainDelta = runStroke(plainMesh, plain, press);
    REQUIRE(plainDelta != nullptr);

    MultiresMesh mesh = goldenSphere(3);
    const std::vector<Vec3> before = mesh.active().positions;
    const std::unique_ptr<StrokeDelta> delta = runStroke(mesh, settings, press);
    REQUIRE(delta != nullptr);
    const PixelProjection project(sphereCamera(), kViewport);
    std::size_t masked = 0;
    for (const uint32_t v : delta->vertices()) {
        // Recorded: a vertex the stencil lets through, which moved.
        masked += project(before[v])->x < 400.0f + 1.0f ? 0 : 1;
        CHECK(mesh.active().positions[v] != before[v]);
    }
    INFO(delta->vertices().size() << " vertices recorded (" << delta->byteSize()
                                  << " bytes) through the stencil, " << plainDelta->vertices().size() << " ("
                                  << plainDelta->byteSize() << " bytes) without it");
    CHECK(masked == 0);
    CHECK(delta->vertices().size() < plainDelta->vertices().size());
    if (mode == SymmetryMode::Off) { // about half the dab
        CHECK(delta->vertices().size() < plainDelta->vertices().size() * 3 / 4);
    }

    delta->undo();
    CHECK(sameBits(mesh.active().positions, before));
    REQUIRE(delta->redo());
    delta->undo();
    CHECK(sameBits(mesh.active().positions, before));
}
