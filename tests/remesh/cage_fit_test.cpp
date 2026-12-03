// The cage fit (remesh/cage_fit.h; docs/design/remesh-rework.md R3, F3): a cage whose vertices
// lie on a sphere has a limit surface inside it; fitted, the limit surface lies on the sphere,
// and the volume it encloses is the sphere's. Open borders stay put, and with a mirror plane
// the cut's vertices stay on the plane.

#include "core/mesh/normals.h"
#include "core/mesh/primitives.h"
#include "core/multires/subdivision.h"
#include "remesh/cage_fit.h"
#include "remesh/remesh.h"
#include "remesh_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace cumadh;
using namespace cumadh::remesh;

namespace {

// The limit positions' largest distance from the unit sphere.
float worstFromSphere(const Mesh& cage) {
    float worst = 0.0f;
    for (const Vec3& p : limitPositions(cage, cage.positions)) {
        worst = std::max(worst, std::fabs(length(p) - 1.0f));
    }
    return worst;
}

// The volume of the cage's smooth surface, approximated by three Catmull-Clark steps.
double smoothVolume(const Mesh& cage) {
    Mesh fine = cage;
    for (int step = 0; step < 3; ++step) {
        SubdivisionResult finer = subdivide(fine, fine.positions);
        REQUIRE(finer.ok());
        fine = std::move(finer.mesh);
    }
    return remesh_test::signedVolume(fine);
}

constexpr double kSphereVolume = 4.0 / 3.0 * 3.14159265358979;

} // namespace

TEST_CASE("The limit position of a regular grid's vertex is the B-spline's", "[remesh]") {
    // A flat 4 x 4 quad grid bent into z = x^2: the bicubic B-spline's limit point of a
    // control point at x is (x - 1, x, x + 1) weighted 1, 4, 1 in each direction.
    Mesh grid;
    for (int y = 0; y <= 4; ++y) {
        for (int x = 0; x <= 4; ++x) {
            grid.positions.push_back(
                {static_cast<float>(x), static_cast<float>(y), static_cast<float>(x * x)});
        }
    }
    for (uint32_t y = 0; y < 4; ++y) {
        for (uint32_t x = 0; x < 4; ++x) {
            const uint32_t a = y * 5 + x;
            grid.addFace({a, a + 1, a + 6, a + 5});
        }
    }
    const std::vector<Vec3> limits = limitPositions(grid, grid.positions);
    REQUIRE(limits.size() == grid.vertexCount());
    const Vec3 centre = limits[2 * 5 + 2]; // x = y = 2, interior
    CHECK(std::fabs(centre.x - 2.0f) < 1e-5f);
    CHECK(std::fabs(centre.y - 2.0f) < 1e-5f);
    CHECK(std::fabs(centre.z - (1.0f + 4.0f * 4.0f + 9.0f) / 6.0f) < 1e-5f);
    // A corner (one face) stays.
    CHECK(limits[0] == grid.positions[0]);
}

TEST_CASE("A sphere's cage is fitted so its smooth surface lies on the sphere", "[remesh]") {
    Mesh cage = makeQuadSphere(6); // vertices on the unit sphere, faces chords
    const Mesh surface = makeQuadSphere(64);
    const float before = worstFromSphere(cage);
    const double volumeBefore = smoothVolume(cage) / kSphereVolume - 1.0;
    CHECK(before > 0.02f);
    CHECK(volumeBefore < -0.03);

    const CageFit fit = fitCage(cage, surface, {});
    CHECK(fit.moved == cage.vertexCount());
    CHECK(fit.undone == 0);
    const float after = worstFromSphere(cage);
    const double volumeAfter = smoothVolume(cage) / kSphereVolume - 1.0;
    CAPTURE(before, after, volumeBefore, volumeAfter, fit.distanceBefore, fit.distanceAfter);
    CHECK(after < 0.1f * before);
    CHECK(std::fabs(volumeAfter) < 0.1 * std::fabs(volumeBefore));
    CHECK(fit.distanceAfter < fit.distanceBefore);
}

TEST_CASE("The cage fit holds open borders, and keeps a symmetry cut on its plane", "[remesh]") {
    // The half of a sphere's cage with x >= 0: its border loop lies on the plane x = 0.
    const Mesh whole = makeQuadSphere(6);
    Mesh half;
    half.positions = whole.positions;
    for (uint32_t f = 0; f < whole.faceCount(); ++f) {
        const std::span<const uint32_t> v = whole.faceVertices(f);
        if (std::all_of(v.begin(), v.end(), [&](uint32_t i) { return whole.positions[i].x >= -1e-6f; })) {
            half.addFace(std::vector<uint32_t>(v.begin(), v.end()));
        }
    }
    std::vector<uint32_t> onPlane;
    for (uint32_t v = 0; v < half.vertexCount(); ++v) {
        if (std::fabs(half.positions[v].x) <= 1e-6f) {
            onPlane.push_back(v);
        }
    }
    REQUIRE(onPlane.size() > 8);
    const Mesh surface = makeQuadSphere(64);

    Mesh held = half;
    fitCage(held, surface, {});
    for (const uint32_t v : onPlane) {
        CHECK(held.positions[v] == half.positions[v]); // an open border: held
    }

    CageFitOptions options;
    options.seam = MirrorPlane{0, 0.0f};
    options.seamSnap = 1e-4f;
    Mesh cut = half;
    fitCage(cut, surface, options);
    uint32_t moved = 0;
    for (const uint32_t v : onPlane) {
        CHECK(cut.positions[v].x == 0.0f);
        moved += cut.positions[v] != half.positions[v] ? 1 : 0;
    }
    CHECK(moved > 0); // the cut moves, along the plane
}

TEST_CASE("The cage fit's undo goes on until no folded face is left, however long the chain", "[remesh]") {
    // A strip of 40 quads along x, all but its last column moved 1.5 quads to +x: only the
    // last quad turns over. Putting its vertices back turns over the one before it, and so
    // on down the strip: a chain of 40 folds, each found only once the one after it is undone.
    constexpr uint32_t kQuads = 40;
    Mesh strip;
    for (uint32_t i = 0; i <= kQuads; ++i) {
        strip.positions.push_back({static_cast<float>(i), 0.0f, 0.0f});
        strip.positions.push_back({static_cast<float>(i), 1.0f, 0.0f});
    }
    for (uint32_t i = 0; i < kQuads; ++i) {
        strip.addFace({2 * i, 2 * i + 2, 2 * i + 3, 2 * i + 1});
    }
    const std::vector<Vec3> before = strip.positions;
    for (uint32_t v = 0; v < 2 * kQuads; ++v) {
        strip.positions[v].x += 1.5f;
    }
    const Adjacency adjacency = buildAdjacency(strip);
    const uint32_t undone = undoFolds(strip, adjacency, before);
    CHECK(undone == 2 * kQuads);
    for (uint32_t f = 0; f < strip.faceCount(); ++f) {
        CAPTURE(f);
        CHECK(dot(polygonNormalTimesTwoArea(strip, f), polygonNormalTimesTwoArea(strip, before, f)) > 0.0f);
    }
}

TEST_CASE("With symmetry, the base's smooth surface has no groove along the seam", "[remesh]") {
    // A sphere remeshed with symmetry: the cut is fitted as the interior it becomes once welded,
    // so no groove runs along the plane. Fitted as an open border, the seam's limit positions
    // lay 8 times further from the source than the rest's at most and 33 times on average;
    // fitted as the interior, 2 and 4 times. What is left is the fit's convergence, not the
    // rule: the seam row starts further in than its neighbours (a ridge one row wide), which
    // the damped rounds close at about half per round instead of a fifth.
    RemeshSource source;
    source.surface = makeQuadSphere(48);
    RemeshOptions options;
    options.targetFaces = 600;
    options.levels = 1;
    options.symmetry = MirrorPlane{0, 0.0f};
    ReprojectSettings levels;
    levels.levels = options.levels;
    const RemeshResult result = remeshSurface(source, options, levels, {});
    INFO(result.error);
    REQUIRE(result.ok);
    REQUIRE(result.report.unweldedSeam == 0);
    const Mesh& base = result.mesh->base();
    const std::vector<Vec3> limits = limitPositions(base, base.positions);
    REQUIRE(limits.size() == base.vertexCount());
    Mesh seam;
    Mesh away;
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        (base.positions[v].x == 0.0f ? seam : away).positions.push_back(limits[v]);
    }
    REQUIRE(seam.vertexCount() > 8);
    const remesh_test::Deviation onSeam = remesh_test::oneSidedDeviation(seam, source.surface);
    const remesh_test::Deviation offSeam = remesh_test::oneSidedDeviation(away, source.surface);
    CAPTURE(seam.vertexCount(), onSeam.max, onSeam.mean, offSeam.max, offSeam.mean);
    CHECK(onSeam.max <= 2.5 * offSeam.max);
    CHECK(onSeam.mean <= 6.0 * offSeam.mean);
}
