// Ambient occlusion and cavity against analytic values (src/bake/occlusion.h), and the
// bake job's contract: deterministic for any thread count, cancellable, with progress,
// supersampling and UDIM tiles (src/bake/bake_maps.h).

#include "bake/bake_maps.h"
#include "bake_test_meshes.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::bake;

namespace {

constexpr double kPi = 3.14159265358979323846;

// A floor at z = 0 over [-5, 5]^2 and a wall in the plane x = 1, from the floor up.
Mesh floorAndWall() {
    Mesh mesh = testing::uvPlane(1, 10.0f);
    for (Vec3& p : mesh.positions) {
        p = p + Vec3{-5.0f, -5.0f, 0.0f};
    }
    mesh.uvs.clear();
    const uint32_t first = mesh.vertexCount();
    mesh.positions.push_back({1, -5, 0});
    mesh.positions.push_back({1, 5, 0});
    mesh.positions.push_back({1, 5, 10});
    mesh.positions.push_back({1, -5, 10});
    mesh.addFace({first, first + 1, first + 2, first + 3});
    return mesh;
}

Mesh roundSphere(uint32_t n) {
    Mesh mesh = testing::uvQuadSphere(n);
    for (Vec3& p : mesh.positions) {
        p = normalize(p);
    }
    return mesh;
}

BakeSettings raySettings(uint32_t width, uint32_t height, MapRequest map) {
    BakeSettings settings;
    settings.method = Method::RayCasting;
    settings.width = width;
    settings.height = height;
    settings.maps = {map};
    return settings;
}

} // namespace

TEST_CASE("Ambient occlusion beside a wall matches the cosine-weighted disk segment", "[bake][ao]") {
    const Mesh target = testing::uvPlane(1, 1.0f); // the floor's [0, 1]^2, wall at its x = 1 edge
    const Mesh source = floorAndWall();
    MapRequest ao;
    ao.kind = MapKind::AmbientOcclusion;
    ao.rays = 1024;
    ao.distance = 1.0f;
    BakeSettings settings = raySettings(16, 1, ao);
    settings.smoothTarget = false;
    const BakeResult result = bakeMaps({&target, &source}, settings);
    REQUIRE(result.ok);
    REQUIRE(result.misses == 0);
    for (uint32_t x = 0; x < 16; ++x) {
        const double k = 1.0 - (x + 0.5) / 16.0; // distance to the wall over the reach
        const double expected = 1.0 - (std::acos(k) - k * std::sqrt(1.0 - k * k)) / kPi;
        CHECK(std::fabs(result.maps[0].tiles[0].texel(x, 0)[0] - expected) < 0.01);
    }
    // Next to the wall half the sky is gone; far from it, none.
    CHECK(std::fabs(result.maps[0].tiles[0].texel(15, 0)[0] - 0.5f) < 0.05f);
    CHECK(result.maps[0].tiles[0].texel(0, 0)[0] > 0.95f);
}

// Audit 2026-11-25: the bake used to "succeed" with no tile and no file.
TEST_CASE("A target whose UVs lie outside every UDIM tile is an error, not an empty bake", "[bake]") {
    Mesh target = testing::uvPlane(1, 1.0f);
    for (Vec2& uv : target.uvs) {
        uv.x -= 5.0f; // all of it left of u = 0
    }
    const Mesh source = floorAndWall();
    MapRequest ao;
    ao.kind = MapKind::AmbientOcclusion;
    ao.rays = 16;
    ao.distance = 1.0f;
    const BakeResult result = bakeMaps({&target, &source}, raySettings(4, 4, ao));
    CHECK_FALSE(result.ok);
    CHECK(result.error.find("outside every UDIM tile") != std::string::npos);
}

TEST_CASE("Cavity is one half on flat ground and brighter on a convex sphere", "[bake][cavity]") {
    MapRequest cavityMap;
    cavityMap.kind = MapKind::Cavity;
    cavityMap.rays = 1024;
    cavityMap.distance = 0.5f;
    SECTION("flat") {
        const Mesh target = testing::uvPlane(1, 1.0f);
        Mesh ground = testing::uvPlane(1, 10.0f);
        for (Vec3& p : ground.positions) {
            p = p + Vec3{-5.0f, -5.0f, 0.0f};
        }
        BakeSettings settings = raySettings(4, 4, cavityMap);
        settings.smoothTarget = false;
        const BakeResult result = bakeMaps({&target, &ground}, settings);
        REQUIRE(result.ok);
        for (const float value : result.maps[0].tiles[0].pixels()) {
            CHECK(value == 0.5f);
        }
    }
    SECTION("sphere") {
        // Radius 1, reach 0.5: 0.5 + 0.5 (0.5 / 2)^2.
        const Mesh target = testing::uvQuadSphere(4);
        const Mesh source = roundSphere(24);
        BakeSettings settings = raySettings(32, 32, cavityMap);
        settings.smoothSteps = 2;
        const BakeResult result = bakeMaps({&target, &source}, settings);
        REQUIRE(result.ok);
        const BakedTile& image = result.maps[0].tiles[0];
        double sum = 0.0;
        uint32_t count = 0;
        for (std::size_t i = 0; i < image.coverage.size(); ++i) {
            if (image.coverage[i] == Coverage::Surface) {
                sum += image.pixels()[i];
                ++count;
            }
        }
        REQUIRE(count > 100);
        CHECK(std::fabs(sum / count - 0.53125) < 0.006);
    }
}

TEST_CASE("Baked maps are bit-identical for any thread count", "[bake][determinism]") {
    const Mesh target = testing::uvQuadSphere(3);
    const Mesh source = roundSphere(12);
    MapRequest ao;
    ao.kind = MapKind::AmbientOcclusion;
    ao.rays = 8;
    MapRequest vdm;
    vdm.kind = MapKind::VectorDisplacement;
    MapRequest normalMap;
    normalMap.kind = MapKind::TangentNormal;
    BakeSettings settings = raySettings(48, 48, ao);
    settings.maps = {ao, vdm, normalMap};
    settings.smoothSteps = 1;
    settings.supersampling = 2;
    std::vector<std::vector<float>> reference;
    for (const unsigned threads : {1u, 3u, 8u}) {
        settings.threads = threads;
        const BakeResult result = bakeMaps({&target, &source}, settings);
        REQUIRE(result.ok);
        std::vector<std::vector<float>> pixels;
        for (const BakedMap& map : result.maps) {
            pixels.push_back(map.tiles[0].pixels());
        }
        if (reference.empty()) {
            reference = pixels;
        } else {
            CHECK(pixels == reference);
        }
    }
}

TEST_CASE("A bake reports progress and stops when cancelled", "[bake][job]") {
    const Mesh target = testing::uvPlane(2, 1.0f);
    const Mesh source = testing::uvPlane(4, 1.0f);
    MapRequest height;
    height.kind = MapKind::Displacement;
    BakeSettings settings = raySettings(16, 64, height);
    settings.threads = 2;
    std::vector<double> reported;
    BakeControl control;
    control.progress = [&reported](double fraction) { reported.push_back(fraction); };
    const BakeResult done = bakeMaps({&target, &source}, settings, control);
    REQUIRE(done.ok);
    REQUIRE(reported.size() >= 2);
    CHECK(std::is_sorted(reported.begin(), reported.end()));
    CHECK(reported.back() == 1.0);

    std::atomic<bool> cancel{false};
    control.cancel = &cancel;
    control.progress = [&cancel](double) { cancel = true; }; // cancel after the first batch
    const BakeResult cancelled = bakeMaps({&target, &source}, settings, control);
    CHECK_FALSE(cancelled.ok);
    CHECK(cancelled.cancelled);
    CHECK(cancelled.samples == 0); // nothing is returned half done
}

TEST_CASE("Supersampling a linear field changes nothing and bad settings are refused", "[bake][job]") {
    Mesh target = testing::uvPlane(2, 1.0f);
    Mesh source = target;
    for (Vec3& p : source.positions) {
        p.z = 0.2f * p.x + 0.1f * p.y;
    }
    MapRequest height;
    height.kind = MapKind::Displacement;
    BakeSettings settings = raySettings(8, 8, height);
    settings.smoothTarget = false;
    settings.method = Method::Subdivision; // same topology: exact
    const BakeResult once = bakeMaps({&target, &source}, settings);
    settings.supersampling = 4;
    const BakeResult sixteen = bakeMaps({&target, &source}, settings);
    REQUIRE(once.ok);
    REQUIRE(sixteen.ok);
    CHECK(once.method == Method::Subdivision);
    CHECK(sixteen.samples == 16 * once.samples);
    for (std::size_t i = 0; i < once.maps[0].tiles[0].pixels().size(); ++i) {
        CHECK(std::fabs(once.maps[0].tiles[0].pixels()[i] - sixteen.maps[0].tiles[0].pixels()[i]) < 1e-5f);
    }
    settings.supersampling = 0;
    CHECK_FALSE(bakeMaps({&target, &source}, settings).ok);
    settings.supersampling = 1;
    settings.udims = {1000};
    CHECK_FALSE(bakeMaps({&target, &source}, settings).ok);
    settings.udims.clear();
    target.uvs.clear();
    CHECK_FALSE(bakeMaps({&target, &source}, settings).ok);
}

TEST_CASE("Each UDIM tile the UVs use becomes its own image", "[bake][udim]") {
    // The plane's left half in tile 1001, its right half moved to tile 1003.
    Mesh target = testing::uvPlane(2, 1.0f);
    for (uint32_t f = 0; f < target.faceCount(); ++f) {
        const Face face = target.faces[f];
        bool right = true;
        for (uint32_t c = 0; c < face.cornerCount; ++c) {
            right = right && target.positions[target.corners[face.firstCorner + c]].x >= 0.5f;
        }
        for (uint32_t c = 0; right && c < face.cornerCount; ++c) {
            target.uvs[face.firstCorner + c].x += 2.0f - 0.5f;
        }
    }
    MapRequest vdm;
    vdm.kind = MapKind::VectorDisplacement;
    BakeSettings settings = raySettings(8, 8, vdm);
    settings.smoothTarget = false;
    settings.method = Method::Subdivision;
    settings.padding = 0;
    const BakeResult result = bakeMaps({&target, &target}, settings);
    REQUIRE(result.ok);
    REQUIRE(result.maps[0].tiles.size() == 2);
    CHECK(result.maps[0].tiles[0].tile.number() == 1001);
    CHECK(result.maps[0].tiles[1].tile.number() == 1003);
    // Each tile holds half the plane: u in [0, 0.5) of 1001 and [2.0, 2.5) of 1003.
    for (const BakedTile& image : result.maps[0].tiles) {
        CHECK(image.coverageAt(1, 4) == Coverage::Surface);
        CHECK(image.coverageAt(6, 4) == Coverage::Empty);
    }
    settings.udims = {1003};
    const BakeResult one = bakeMaps({&target, &target}, settings);
    REQUIRE(one.maps[0].tiles.size() == 1);
    CHECK(one.maps[0].tiles[0].tile.number() == 1003);
}

TEST_CASE("Each texel draws its own AO directions so noise averages out", "[bake][ao]") {
    // One ray per texel beside the wall: a texel reads 0 or 1, and a column of texels (all
    // at one distance from the wall) averages towards the analytic value only if every
    // texel draws its own direction. Directions shared by all texels would give every
    // texel of a column the same 0 or 1.
    const Mesh target = testing::uvPlane(1, 1.0f);
    const Mesh source = floorAndWall();
    MapRequest ao;
    ao.kind = MapKind::AmbientOcclusion;
    ao.rays = 1;
    ao.distance = 1.0f;
    BakeSettings settings = raySettings(32, 128, ao);
    settings.smoothTarget = false;
    const BakeResult result = bakeMaps({&target, &source}, settings);
    REQUIRE(result.ok);
    double error = 0.0;
    for (uint32_t x = 0; x < 32; ++x) {
        double sum = 0.0;
        for (uint32_t y = 0; y < 128; ++y) {
            sum += result.maps[0].tiles[0].texel(x, y)[0];
        }
        const double k = 1.0 - (x + 0.5) / 32.0;
        const double expected = 1.0 - (std::acos(k) - k * std::sqrt(1.0 - k * k)) / kPi;
        error += std::fabs(sum / 128.0 - expected);
    }
    INFO("mean column error " << error / 32.0);
    CHECK(error / 32.0 < 0.08);
}
