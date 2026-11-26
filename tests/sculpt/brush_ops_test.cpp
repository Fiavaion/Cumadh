// The brush operators' behaviour (MUDBOX_PARITY §3), each on a few vertices with hand-set
// weights and dab frames, and the stroke engine's per-brush hooks (plane lock, one press,
// scatter). The golden tests (brush_golden_test.cpp) fix each brush's whole stroke; these
// say what each operator is meant to do, so a golden that drifts can be judged.

#include "core/mesh/mesh.h"
#include "sculpt/ops/amplify_op.h"
#include "sculpt/ops/bulge_op.h"
#include "sculpt/ops/contrast_op.h"
#include "sculpt/ops/fill_op.h"
#include "sculpt/ops/flatten_op.h"
#include "sculpt/ops/foamy_op.h"
#include "sculpt/ops/knife_op.h"
#include "sculpt/ops/pinch_op.h"
#include "sculpt/ops/scrape_op.h"
#include "sculpt/ops/smear_op.h"
#include "sculpt/ops/spray_op.h"
#include "sculpt/ops/wax_op.h"
#include "sculpt/stroke_engine.h"
#include "sculpt_test_support.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

using namespace cumadh;
using namespace cumadh::sculpt;
using namespace cumadh::sculpt::test;
using Catch::Approx;

namespace {

// A dab at the origin, radius 1, on the plane z = 0 (normal +z), moving along +y.
WorldDab flatDab(bool invert = false) {
    WorldDab dab;
    dab.radius = 1.0f;
    dab.strength = 1.0f;
    dab.invert = invert;
    dab.averageNormal = Vec3{0.0f, 0.0f, 1.0f};
    dab.planeNormal = dab.averageNormal;
    dab.strokeDirection = Vec3{0.0f, 1.0f, 0.0f};
    return dab;
}

// Runs `op` on `points` (every weight `weight`), with optional neighbour means and vertex
// normals, and returns the new positions.
std::vector<Vec3> run(const BrushOp& op, const std::vector<Vec3>& points, const WorldDab& dab,
                      float weight = 1.0f, const std::vector<Vec3>& means = {},
                      const std::vector<Vec3>& normals = {}) {
    Mesh level;
    level.positions = points;
    std::vector<uint32_t> vertices;
    for (uint32_t v = 0; v < points.size(); ++v) {
        vertices.push_back(v);
    }
    const std::vector<float> weights(points.size(), weight);
    std::vector<Vec3> out(points.size());
    const BrushInput input{level, vertices, weights, points, means, dab, normals};
    op.apply(input, out);
    return out;
}

} // namespace

TEST_CASE("Pinch pulls toward the stroke's centre line, keeping height and position along it",
          "[sculpt][brush]") {
    const PinchOp pinch;
    const std::vector<Vec3> p = {{0.4f, 0.3f, -0.1f}};
    const float t = PinchOp::kGain; // weight 1
    const Vec3 pulled = run(pinch, p, flatDab())[0];
    CHECK(pulled.x == Approx(0.4f * (1.0f - t)));
    CHECK(pulled.y == Approx(0.3f));                                       // along the stroke: untouched
    CHECK(pulled.z == Approx(-0.1f));                                      // height: untouched
    CHECK(run(pinch, p, flatDab(true))[0].x == Approx(0.4f * (1.0f + t))); // Ctrl pushes away
}

TEST_CASE("Flatten, Scrape and Fill move toward the dab's plane from the sides they act on",
          "[sculpt][brush]") {
    const std::vector<Vec3> p = {{0.1f, 0.0f, 0.2f}, {-0.1f, 0.0f, -0.2f}};
    WorldDab dab = flatDab();
    dab.planeOrigin = Vec3{0.0f, 0.0f, 0.0f};

    const std::vector<Vec3> flat = run(FlattenOp{}, p, dab);
    CHECK(flat[0].z == Approx(0.0f)); // weight 1: onto the plane, from above and below
    CHECK(flat[1].z == Approx(0.0f));
    CHECK(run(FlattenOp{}, p, dab, 0.5f)[0].z == Approx(0.1f));     // half way at weight 0.5
    CHECK(run(FlattenOp{}, p, flatDab(true))[0].z == Approx(0.4f)); // Ctrl: away from it

    const std::vector<Vec3> scraped = run(ScrapeOp{}, p, dab);
    CHECK(scraped[0].z == Approx(0.0f)); // above: cut down
    CHECK(scraped[1].z == -0.2f);        // below: left
    const std::vector<Vec3> filled = run(FillOp{}, p, dab);
    CHECK(filled[0].z == 0.2f);         // above: left
    CHECK(filled[1].z == Approx(0.0f)); // below: raised
    // Ctrl swaps them.
    CHECK(run(ScrapeOp{}, p, flatDab(true))[1].z == Approx(0.0f));
    CHECK(run(FillOp{}, p, flatDab(true))[0].z == Approx(0.0f));
}

TEST_CASE("Wax rises toward a cap above the plane, slowing as it nears it", "[sculpt][brush]") {
    WorldDab dab = flatDab();
    const float cap = WaxOp::kCap; // radius 1
    const std::vector<Vec3> p = {{0.0f, 0.0f, -0.2f}, {0.0f, 0.0f, cap * 0.5f}, {0.0f, 0.0f, cap * 2.0f}};
    const std::vector<Vec3> waxed = run(WaxOp{}, p, dab);
    CHECK(waxed[0].z == Approx(-0.2f + WaxOp::kRate));             // far below the cap: full rate
    CHECK(waxed[1].z == Approx(cap * 0.5f + WaxOp::kRate * 0.5f)); // half way up: half rate
    CHECK(waxed[1].z <= cap);
    CHECK(waxed[2].z == cap * 2.0f);                         // above the cap: left
    CHECK(run(WaxOp{}, p, flatDab(true))[2].z < cap * 2.0f); // Ctrl carves
}

TEST_CASE("Contrast scales heights from the dab's plane; Amplify scales detail from the neighbours' mean",
          "[sculpt][brush]") {
    const std::vector<Vec3> p = {{0.0f, 0.0f, 0.2f}, {0.0f, 0.0f, -0.2f}};
    const std::vector<Vec3> contrast = run(ContrastOp{}, p, flatDab());
    CHECK(contrast[0].z == Approx(0.2f * (1.0f + ContrastOp::kGain)));
    CHECK(contrast[1].z == Approx(-0.2f * (1.0f + ContrastOp::kGain)));
    CHECK(run(ContrastOp{}, p, flatDab(true))[0].z == Approx(0.2f * (1.0f - ContrastOp::kGain)));

    const std::vector<Vec3> means = {{0.0f, 0.0f, 0.1f}, {0.0f, 0.0f, -0.2f}};
    const std::vector<Vec3> amplified = run(AmplifyOp{}, p, flatDab(), 1.0f, means);
    CHECK(amplified[0].z == Approx(0.2f + 0.1f * AmplifyOp::kGain)); // away from its mean
    CHECK(amplified[1].z == -0.2f);                                  // no detail: untouched
    CHECK(run(AmplifyOp{}, p, flatDab(true), 1.0f, means)[0].z == Approx(0.2f - 0.1f * AmplifyOp::kGain));
}

TEST_CASE("Bulge and Foamy move along each vertex's own normal", "[sculpt][brush]") {
    const std::vector<Vec3> p = {{0.0f, 0.0f, 0.0f}};
    const std::vector<Vec3> normals = {{1.0f, 0.0f, 0.0f}}; // not the dab's normal
    const Vec3 bulged = run(BulgeOp{}, p, flatDab(), 1.0f, {}, normals)[0];
    CHECK(bulged.x == Approx(BulgeOp::kRate));
    CHECK(bulged.z == 0.0f);
    CHECK(run(BulgeOp{}, p, flatDab(true), 1.0f, {}, normals)[0].x == Approx(-BulgeOp::kRate));

    const std::vector<Vec3> means = {{0.0f, 0.0f, 0.1f}};
    const Vec3 foamed = run(FoamyOp{}, p, flatDab(), 1.0f, means, normals)[0];
    CHECK(foamed.x == Approx(FoamyOp::kRate));         // inflated along its normal
    CHECK(foamed.z == Approx(0.1f * FoamyOp::kRelax)); // and relaxed toward the mean
}

TEST_CASE("Knife sinks and closes in on the centre line; Smear slides along the surface", "[sculpt][brush]") {
    const std::vector<Vec3> p = {{0.2f, 0.0f, 0.0f}};
    const Vec3 cut = run(KnifeOp{}, p, flatDab())[0];
    CHECK(cut.z == Approx(-KnifeOp::kDepth));
    CHECK(cut.x == Approx(0.2f * (1.0f - KnifeOp::kPinch)));
    CHECK(run(KnifeOp{}, p, flatDab(true))[0].z == Approx(KnifeOp::kDepth)); // Ctrl: a ridge

    WorldDab dab = flatDab();
    dab.grabOffset = Vec3{0.1f, 0.0f, 0.3f}; // the cursor moved out of the surface too
    const Vec3 smeared = run(SmearOp{}, p, dab, 0.5f)[0];
    CHECK(smeared.x == Approx(0.25f)); // half the offset, at weight 0.5
    CHECK(smeared.z == 0.0f);          // nothing along the normal
}

TEST_CASE("Imprint presses one dab however far the pen moves", "[sculpt][stroke]") {
    MultiresMesh mesh = goldenSphere(2);
    StrokeSettings settings;
    settings.brush = BrushKind::Imprint;
    settings.preset = defaultBrushPreset(BrushKind::Imprint);
    StrokeEngine engine(mesh, settings, sphereCamera());
    REQUIRE(engine.begin());
    for (const input::PointerSample& sample :
         curvedStroke(Vec2{360.0f, 280.0f}, Vec2{400.0f, 250.0f}, Vec2{440.0f, 300.0f}, 30)) {
        engine.add(sample, kViewport);
    }
    REQUIRE(engine.finish("test") != nullptr);
    CHECK(engine.stats().dabs > 1);
    CHECK(engine.stats().hits == 1);
}

TEST_CASE("Spray scatters a fixed number of dabs per stroke dab, the same for the same stroke",
          "[sculpt][stroke]") {
    const auto sprayed = [](Vec2 start, std::vector<Vec3>& positions) {
        MultiresMesh mesh = goldenSphere(2);
        StrokeSettings settings;
        settings.brush = BrushKind::Spray;
        settings.preset = defaultBrushPreset(BrushKind::Spray);
        StrokeEngine engine(mesh, settings, sphereCamera());
        REQUIRE(engine.begin());
        engine.add(penAt(0.0, start, 1.0f), kViewport);
        engine.add(penAt(0.01, start + Vec2{60.0f, 10.0f}, 1.0f), kViewport);
        REQUIRE(engine.finish("test") != nullptr);
        positions = mesh.active().positions;
        return engine.stats().dabs;
    };
    const std::vector<Dab> dabs = sampleStroke(
        std::vector{penAt(0.0, Vec2{380.0f, 290.0f}, 1.0f), penAt(0.01, Vec2{440.0f, 300.0f}, 1.0f)},
        defaultBrushPreset(BrushKind::Spray));
    std::vector<Vec3> a;
    std::vector<Vec3> b;
    std::vector<Vec3> c;
    CHECK(sprayed(Vec2{380.0f, 290.0f}, a) == dabs.size() * SprayOp::kScatter);
    sprayed(Vec2{380.0f, 290.0f}, b);
    sprayed(Vec2{380.5f, 290.0f}, c); // another stroke: another seed
    CHECK(a == b);
    CHECK(a != c);
}
