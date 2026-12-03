// Guide curves steer the remesher (src/remesh/guide_field.h, quad_remesh.h's
// FieldConstraints::guides, remesh.h; PRD M5 "Guide curves painted on surface ->
// orientation-field constraints (Instant Meshes method); curve density influence" and the
// must "Guide curves visibly steer edge flow on the test head (loops around eyes/mouth)";
// ADR-026). The visual half of the must is `cumadh --smoke-guides` (tests/golden/
// guides_off.png, guides_on.png); this is its measured half: the mean angle between the new
// edges near the curves and the curves (guide_field.h measureGuideAlignment), with and
// without them.

#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "remesh/guide_field.h"
#include "remesh/remesh.h"
#include "remesh_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>
#include <span>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

constexpr uint32_t kLoopPoints = 128;

struct Run {
    Mesh base;
    double seconds = 0.0;
};

// The test head (core/mesh/primitives.h) of `cells` x `cells` quads a cube side, remeshed to
// `quads` with `guides`.
Run remeshHead(uint32_t cells, uint32_t quads, const std::vector<std::vector<Vec3>>& guides,
               float density = 1.0f, std::optional<MirrorPlane> symmetry = std::nullopt) {
    const MultiresMesh head(makeTestHead(cells));
    const RemeshSource source = takeSource(head, 0);
    RemeshOptions options;
    options.targetFaces = quads;
    options.levels = 1;
    options.guideCurves = guides;
    options.guideDensity = density;
    options.symmetry = symmetry;
    const auto start = std::chrono::steady_clock::now();
    RemeshResult result = remeshSurface(source, options, {}, {});
    Run run;
    run.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    INFO(result.error);
    REQUIRE(result.ok);
    run.base = result.mesh->base();
    return run;
}

// Half a quad side at `quads` quads: the band the alignment is measured in.
float halfSide(const Mesh& mesh, uint32_t quads) {
    return 0.5f * static_cast<float>(std::sqrt(remesh_test::areaOf(mesh) / quads));
}

} // namespace

// PRD M5's guide must, measured: at 10 000 quads an eye's loop is about seven quads across,
// enough room for the four singularities a loop needs inside it (at 2 000 the field turns
// with the curves but the quads cannot: ADR-026).
TEST_CASE("Guide curves pull the edges near them along the curves on the test head", "[remesh][guides]") {
    constexpr uint32_t kQuads = 10000;
    const std::vector<std::vector<Vec3>> loops = testHeadLoops(kLoopPoints);
    const Run without = remeshHead(80, kQuads, {});
    const Run with = remeshHead(80, kQuads, loops);
    const float band = halfSide(without.base, kQuads);
    const GuideField field(loops, 2.0f * band);
    const GuideAlignment free = measureGuideAlignment(without.base, field, band);
    const GuideAlignment guided = measureGuideAlignment(with.base, field, band);
    // The numbers PRD M5's guide must reports (docs/STATUS.md), printed for the record.
    std::printf(
        "guides: without %.2f deg (%zu edges, %.1f %% within 15 deg, %.2f s), with %.2f deg (%zu edges, "
        "%.1f %% within 15 deg, %.2f s)\n",
        free.meanDegrees, free.edges, 100.0 * free.alignedShare, without.seconds, guided.meanDegrees,
        guided.edges, 100.0 * guided.alignedShare, with.seconds);
    REQUIRE(free.edges > 100);
    REQUIRE(guided.edges > 100);
    // Unsteered edges cross the curves at any angle (a uniform spread averages 22.5 degrees).
    CHECK(free.meanDegrees > 18.0);
    // QuadriFlow's integer solve makes the exact figure sensitive to its input (12.6 degrees on
    // this input on Windows; 13.6 to 19 on near inputs, docs/STATUS.md): a margin only. 10 %
    // since the first macOS CI run (18.7 against 21.9 degrees there, 14.4 % better; user
    // decision 2026-11-26); the share within 15 degrees below is the second check.
    CHECK(guided.meanDegrees < 0.9 * free.meanDegrees);
    CHECK(guided.alignedShare > free.alignedShare + 0.1);
    const MeshStats stats = measureMesh(with.base);
    CHECK(stats.quadFraction() >= 0.98);
    CHECK(stats.nonManifoldEdges == 0);
}

TEST_CASE("Curve density makes the quads along guide curves smaller", "[remesh][guides]") {
    constexpr uint32_t kQuads = 2000;
    const std::vector<std::vector<Vec3>> loops = testHeadLoops(kLoopPoints);
    const Run plain = remeshHead(48, kQuads, loops, 1.0f);
    const Run dense = remeshHead(48, kQuads, loops, 3.0f);
    const float band = halfSide(plain.base, kQuads);
    const GuideField field(loops, 2.0f * band);
    // The mean edge within `band` of a curve, and beyond the field's reach (two bands).
    struct Edges {
        double near = 0.0;
        double far = 0.0;
    };
    const auto meanEdges = [&](const Mesh& mesh) {
        double sums[2] = {0.0, 0.0};
        std::size_t counts[2] = {0, 0};
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            const std::span<const uint32_t> v = mesh.faceVertices(f);
            for (std::size_t k = 0; k < v.size(); ++k) {
                const Vec3 a = mesh.positions[v[k]];
                const Vec3 b = mesh.positions[v[(k + 1) % v.size()]];
                const GuideField::Nearest closest = field.nearest((a + b) * 0.5f);
                const int which = !closest.found ? 1 : closest.distance <= band ? 0 : -1;
                if (which >= 0) {
                    sums[which] += length(b - a);
                    ++counts[which];
                }
            }
        }
        Edges edges;
        edges.near = counts[0] == 0 ? 0.0 : sums[0] / static_cast<double>(counts[0]);
        edges.far = counts[1] == 0 ? 0.0 : sums[1] / static_cast<double>(counts[1]);
        return edges;
    };
    const Edges plainEdges = meanEdges(plain.base);
    const Edges denseEdges = meanEdges(dense.base);
    std::printf(
        "guide density 3: mean edge near the curves %.4f, away %.4f (density 1: %.4f, %.4f), %u faces "
        "(%u)\n",
        denseEdges.near, denseEdges.far, plainEdges.near, plainEdges.far, dense.base.faceCount(),
        plain.base.faceCount());
    REQUIRE(plainEdges.near > 0.0);
    REQUIRE(plainEdges.far > 0.0);
    REQUIRE(denseEdges.far > 0.0);
    // Density 3 shortens the edges near the curves, both outright and against the edges away
    // from them. QuadriFlow's std::shuffle differs between standard libraries, and so do the
    // quads (near: MSVC 0.78 of density 1's, libstdc++ 0.86; near over away: 0.84 and 0.87):
    // bars both meet, where density 1 against itself measures 1. Since the remesh untangles
    // QuadriFlow's folds (fix request C-002), density 1's knots along the curves no longer
    // stretch its near edges: MSVC near 0.87, near over away 0.92.
    CHECK(denseEdges.near < 0.9 * plainEdges.near);
    CHECK(denseEdges.near / denseEdges.far < 0.95 * (plainEdges.near / plainEdges.far));
    CHECK(dense.base.faceCount() < 2 * kQuads); // the density is normalised: near the target
}

TEST_CASE("A guide curve on one side steers both halves of a symmetric remesh", "[remesh][guides]") {
    constexpr uint32_t kQuads = 10000;
    const std::vector<std::vector<Vec3>> loops = testHeadLoops(kLoopPoints);
    // Only the right eye's loop (x < 0): the half kept is x > 0, so it is steered by the
    // mirrored copy of the curve alone.
    const Run run = remeshHead(80, kQuads, {loops[0]}, 1.0f, MirrorPlane{0, 0.0f});
    const float band = halfSide(run.base, kQuads);
    const GuideAlignment drawn = measureGuideAlignment(run.base, GuideField({loops[0]}, 2 * band), band);
    const GuideAlignment mirrored = measureGuideAlignment(run.base, GuideField({loops[1]}, 2 * band), band);
    INFO("drawn side " << drawn.meanDegrees << " deg, mirrored side " << mirrored.meanDegrees << " deg");
    REQUIRE(drawn.edges > 30);
    CHECK(drawn.meanDegrees < 19.0);
    CHECK(std::abs(drawn.meanDegrees - mirrored.meanDegrees) < 1.0); // the halves mirror each other
}

// Rework R5 (ADR-026 amendment): the curves are resampled and smoothed before they steer.
TEST_CASE("Guide curves are resampled evenly and smoothed, closed loops staying closed", "[remesh][guides]") {
    // A zigzag along x (0.1 up and down every 0.2) and a square loop of side 2.
    std::vector<Vec3> zigzag;
    for (int i = 0; i <= 20; ++i) {
        zigzag.push_back({0.2f * static_cast<float>(i), i % 2 == 0 ? 0.0f : 0.1f, 0.0f});
    }
    const std::vector<Vec3> square = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {-1, -1, 0}};
    const std::vector<std::vector<Vec3>> smoothed = smoothGuideCurves({zigzag, square, {{0, 0, 0}}}, 0.05f);
    REQUIRE(smoothed.size() == 2); // the one-point curve is dropped
    const std::vector<Vec3>& line = smoothed[0];
    CHECK(line.front() == zigzag.front());
    CHECK(line.back() == zigzag.back());
    float wobble = 0.0f;
    for (std::size_t i = 4; i + 4 < line.size(); ++i) {
        wobble = std::max(wobble, std::abs(line[i].y - 0.05f));
    }
    INFO("largest distance from the zigzag's middle line " << wobble);
    CHECK(wobble < 0.035f); // the corners at 0 and 0.1 smoothed toward 0.05
    const std::vector<Vec3>& loop = smoothed[1];
    CHECK(loop.front() == loop.back());
    CHECK(loop.size() > 150); // 8 units at 0.05
    for (std::size_t i = 0; i + 1 < loop.size(); ++i) {
        CHECK(length(loop[i + 1] - loop[i]) < 0.06f);
    }
}

TEST_CASE("Where two guide curves cross far from 90 degrees the shorter gives way", "[remesh][guides]") {
    // A long curve along x and a short one at 45 degrees through the origin; a third, short,
    // along y, crossing the long one at 90 degrees farther along.
    const std::vector<Vec3> along = {{-2, 0, 0}, {6, 0, 0}};
    const std::vector<Vec3> diagonal = {{-0.5f, -0.5f, 0}, {0.5f, 0.5f, 0}};
    const std::vector<Vec3> across = {{4, -0.5f, 0}, {4, 0.5f, 0}};
    const GuideField field({along, diagonal, across}, 0.4f);
    const auto angleTo = [](Vec3 t, Vec3 d) { return std::abs(dot(t, normalize(d))); };
    // At the crossing the long curve wins.
    const GuideField::Steer atCrossing = field.steer({0.01f, 0.02f, 0}, 0.1f);
    REQUIRE(atCrossing.found);
    CHECK(angleTo(atCrossing.tangent, {1, 0, 0}) > 0.999f);
    // On the short curve away from the long one, it steers alone, fully.
    const GuideField::Steer onDiagonal = field.steer({0.45f, 0.45f, 0}, 0.1f);
    REQUIRE(onDiagonal.found);
    CHECK(angleTo(onDiagonal.tangent, {1, 1, 0}) > 0.999f);
    CHECK(onDiagonal.weight == 1.0f);
    // A crossing at 90 degrees: a cross field follows both, so neither gives way; on the short
    // curve, just off the long one, the short curve is the nearer and steers.
    const GuideField::Steer onAcross = field.steer({4.0f, 0.25f, 0}, 0.1f);
    REQUIRE(onAcross.found);
    CHECK(angleTo(onAcross.tangent, {0, 1, 0}) > 0.999f);
    CHECK(onAcross.weight == 1.0f);
}
