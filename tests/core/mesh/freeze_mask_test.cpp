// Whole-level freeze operations (core/mesh/freeze_mask.h; MUDBOX_PARITY §7 "invert,
// clear, freeze border of level, freeze by curvature"; ADR-014).

#include "core/mesh/freeze_mask.h"
#include "core/mesh/primitives.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace cumadh;

namespace {

// A flat n x n grid of unit quads in the z = 0 plane, `height(x, y)` lifting it.
template <typename Height>
Mesh grid(uint32_t n, Height height) {
    Mesh mesh;
    for (uint32_t y = 0; y <= n; ++y) {
        for (uint32_t x = 0; x <= n; ++x) {
            mesh.positions.push_back(Vec3{float(x), float(y), height(x, y)});
        }
    }
    for (uint32_t y = 0; y < n; ++y) {
        for (uint32_t x = 0; x < n; ++x) {
            const uint32_t a = y * (n + 1) + x;
            mesh.addFace({a, a + 1, a + n + 2, a + n + 1});
        }
    }
    return mesh;
}

Mesh flatGrid(uint32_t n) {
    return grid(n, [](uint32_t, uint32_t) { return 0.0f; });
}

float median(std::vector<float> values) {
    std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
    return values[values.size() / 2];
}

} // namespace

TEST_CASE("Invert freeze turns every value into one minus it", "[core][freeze]") {
    Mesh mesh = flatGrid(1);
    CHECK(invertedFreeze(mesh) == std::vector<float>(4, 1.0f)); // no mask: all free, so all frozen
    mesh.freeze = {0.0f, 0.25f, 1.0f, 0.5f};
    CHECK(invertedFreeze(mesh) == std::vector<float>{1.0f, 0.75f, 0.0f, 0.5f});
}

TEST_CASE("Relative curvature reads 1 on a sphere 0 on a plane and ignores scale", "[core][freeze]") {
    Mesh sphere = makeQuadSphere(8);
    const std::vector<float> curvature = relativeCurvature(sphere);
    REQUIRE(curvature.size() == sphere.positions.size());
    CHECK(median(curvature) > 0.8f);
    CHECK(median(curvature) < 1.25f);
    for (Vec3& p : sphere.positions) {
        p = p * 10.0f;
    }
    const std::vector<float> scaled = relativeCurvature(sphere);
    for (std::size_t v = 0; v < curvature.size(); ++v) {
        CHECK(std::fabs(scaled[v] - curvature[v]) <= 1e-3f * curvature[v] + 1e-6f);
    }
    // A plane, its open border included, is not curved at all.
    for (const float c : relativeCurvature(flatGrid(6))) {
        CHECK(c == 0.0f);
    }
}

TEST_CASE("Freeze by curvature freezes the ridge and keeps what was frozen", "[core][freeze]") {
    // A grid with a sharp ridge along x = 4.
    Mesh mesh = grid(8, [](uint32_t x, uint32_t) { return x == 4 ? 1.0f : 0.0f; });
    mesh.freeze.assign(mesh.positions.size(), 0.0f);
    mesh.freeze[0] = 0.5f; // a corner painted half frozen
    const std::vector<float> curvature = relativeCurvature(mesh);
    const auto at = [](uint32_t x, uint32_t y) { return y * 9 + x; };
    CHECK(curvature[at(4, 4)] > 10.0f * curvature[at(1, 4)] + 1.0f);
    const float threshold = curvature[at(4, 4)] * 0.5f;
    const std::vector<float> mask = curvatureFreeze(mesh, threshold);
    for (uint32_t y = 1; y < 8; ++y) {
        CHECK(mask[at(4, y)] == 1.0f); // the ridge
        CHECK(mask[at(1, y)] == 0.0f); // the flat away from it
    }
    CHECK(mask[0] == 0.5f); // kept: freezing by curvature adds to the mask
    for (std::size_t v = 0; v < mask.size(); ++v) {
        CHECK((mask[v] == 1.0f) == (curvature[v] >= threshold || mesh.freeze[v] == 1.0f));
    }
}

TEST_CASE("Freeze border freezes the open border of a level and nothing of a closed one", "[core][freeze]") {
    Mesh plane = flatGrid(5);
    const std::vector<uint8_t> border = borderVertices(plane);
    std::size_t count = 0;
    for (uint32_t y = 0; y <= 5; ++y) {
        for (uint32_t x = 0; x <= 5; ++x) {
            const bool edge = x == 0 || y == 0 || x == 5 || y == 5;
            CHECK((border[y * 6 + x] != 0) == edge);
            count += border[y * 6 + x];
        }
    }
    CHECK(count == 20);
    plane.freeze.assign(plane.positions.size(), 0.25f);
    const std::vector<float> mask = borderFreeze(plane);
    CHECK(mask[0] == 1.0f);
    CHECK(mask[7] == 0.25f); // inside: kept
    const std::vector<uint8_t> closed = borderVertices(makeQuadSphere(3));
    CHECK(std::count(closed.begin(), closed.end(), uint8_t{1}) == 0);
}

TEST_CASE("Freeze values within the snap of 0 or 1 become exactly 0 or 1", "[core][freeze]") {
    CHECK(snapFreeze(1.0f - 5e-4f) == 1.0f);
    CHECK(snapFreeze(5e-4f) == 0.0f);
    CHECK(snapFreeze(0.5f) == 0.5f);
    CHECK(snapFreeze(0.998f) == 0.998f);
    CHECK(snapFreeze(0.002f) == 0.002f);
}
