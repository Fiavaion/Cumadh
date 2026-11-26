// Map extraction against analytic answers (src/bake/bake_maps.h): vector displacement in
// all four spaces, scalar displacement, normal maps, the two correspondence methods and
// the ray casting sample choices (MUDBOX_PARITY §6, ADR-016, ADR-017).

#include "bake/bake_maps.h"
#include "bake_test_meshes.h"

#include "core/multires/multires_mesh.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::bake;

namespace {

constexpr float kSize = 2.0f; // the test plane spans [0, 2]^2

// A displacement linear in position, with parts along and across the plane.
Vec3 linearField(Vec3 p) { return {0.05f * p.x + 0.02f, -0.03f * p.y, 0.1f * p.x - 0.04f * p.y + 0.05f}; }

// A plane (UV = xy / 2) with two levels, its top level displaced by linearField.
MultiresMesh displacedPlane(const Mesh& base) {
    MultiresMesh mesh(base);
    mesh.addLevel();
    mesh.addLevel();
    const MultiresLevel& top = mesh.levelData(2);
    std::vector<uint32_t> vertices(top.smoothed.size());
    std::vector<Vec3> positions(top.smoothed.size());
    for (uint32_t v = 0; v < vertices.size(); ++v) {
        vertices[v] = v;
        positions[v] = top.smoothed[v] + linearField(top.smoothed[v]);
    }
    REQUIRE(mesh.setPositions(2, vertices, positions));
    return mesh;
}

BakeResult bakeLevels(const MultiresMesh& mesh, std::vector<MapRequest> maps, uint32_t size = 16,
                      Mat3 objectToWorld = kIdentity3) {
    BakeInput input;
    BakeSettings settings;
    std::string error;
    REQUIRE(levelsInput(mesh, 0, 2, input, settings, error));
    settings.width = settings.height = size;
    settings.maps = std::move(maps);
    settings.objectToWorld = objectToWorld;
    BakeResult result = bakeMaps(input, settings);
    REQUIRE(result.ok);
    REQUIRE(result.method == Method::Subdivision);
    REQUIRE(result.misses == 0);
    return result;
}

// The plane point under texel (x, y) of a size x size tile 1001.
Vec3 texelPoint(uint32_t x, uint32_t y, uint32_t size) {
    return {kSize * (x + 0.5f) / size, kSize * (1.0f - (y + 0.5f) / size), 0.0f};
}

// The largest difference between every texel of a 3-channel map and expected(x, y).
template <typename Expected>
float worstTexel(const BakedTile& image, Expected expected) {
    float worst = 0.0f;
    for (uint32_t y = 0; y < image.height(); ++y) {
        for (uint32_t x = 0; x < image.width(); ++x) {
            const float* t = image.texel(x, y);
            const Vec3 e = expected(x, y);
            worst = std::max(worst, length(Vec3{t[0], t[1], t[2]} - e));
        }
    }
    return worst;
}

MapRequest vectorMap(VectorSpace space) {
    MapRequest map;
    map.kind = MapKind::VectorDisplacement;
    map.vectorSpace = space;
    return map;
}

} // namespace

TEST_CASE("Vector displacement of a plane is exact in absolute tangent space", "[bake][vdm]") {
    const MultiresMesh mesh = displacedPlane(testing::uvPlane(4, kSize));
    const BakeResult result = bakeLevels(mesh, {vectorMap(VectorSpace::AbsoluteTangent)});
    REQUIRE(result.maps[0].tiles.size() == 1);
    // u along +X (tangent), v along +Y (bitangent), normal +Z: red = x, green = z, blue = y.
    CHECK(worstTexel(result.maps[0].tiles[0], [](uint32_t x, uint32_t y) {
              const Vec3 d = linearField(texelPoint(x, y, 16));
              return Vec3{d.x, d.z, d.y};
          }) < 2e-5f);
}

TEST_CASE("Absolute tangent space follows the UV layout not the mesh axes", "[bake][vdm]") {
    // UVs turned a quarter: u = y / 2, v = 1 - x / 2, so the tangent is +Y and the bitangent -X.
    Mesh base = testing::uvPlane(4, kSize);
    for (Vec2& uv : base.uvs) {
        uv = {uv.y, 1.0f - uv.x};
    }
    const MultiresMesh mesh = displacedPlane(base);
    const BakeResult result = bakeLevels(mesh, {vectorMap(VectorSpace::AbsoluteTangent)});
    CHECK(worstTexel(result.maps[0].tiles[0], [](uint32_t x, uint32_t y) {
              // Texel centre (u, v) is the point x = 2 (1 - v), y = 2 u.
              const float u = (x + 0.5f) / 16.0f;
              const float v = 1.0f - (y + 0.5f) / 16.0f;
              const Vec3 d = linearField({kSize * (1.0f - v), kSize * u, 0.0f});
              return Vec3{d.y, d.z, -d.x};
          }) < 2e-5f);
}

TEST_CASE("Vector displacement in object world and relative tangent spaces", "[bake][vdm]") {
    const MultiresMesh mesh = displacedPlane(testing::uvPlane(4, kSize));
    const Mat3 turn{0, -1, 0, 1, 0, 0, 0, 0, 1}; // a quarter turn about Z
    const BakeResult result = bakeLevels(mesh,
                                         {vectorMap(VectorSpace::Object), vectorMap(VectorSpace::World),
                                          vectorMap(VectorSpace::RelativeTangent)},
                                         16, turn);
    CHECK(worstTexel(result.maps[0].tiles[0],
                     [](uint32_t x, uint32_t y) { return linearField(texelPoint(x, y, 16)); }) < 2e-5f);
    CHECK(worstTexel(result.maps[1].tiles[0], [](uint32_t x, uint32_t y) {
              const Vec3 d = linearField(texelPoint(x, y, 16));
              return Vec3{-d.y, d.x, d.z};
          }) < 2e-5f);
    // Relative: d = R dP/du + G s N + B dP/dv with dP/du = 2 X, dP/dv = 2 Y, s = 2.
    CHECK(worstTexel(result.maps[2].tiles[0], [](uint32_t x, uint32_t y) {
              const Vec3 d = linearField(texelPoint(x, y, 16));
              return Vec3{d.x, d.z, d.y} / kSize;
          }) < 2e-5f);
}

TEST_CASE("Every vector space decodes back to the object space displacement", "[bake][vdm]") {
    // A skewed frame with a mirrored sign, and uneven UV derivatives.
    TargetSample sample;
    sample.frame = {{0.1f, 0.2f, 0.95f}, {0.9f, -0.1f, 0.05f}, -1.0f};
    sample.dPdu = {1.5f, 0.1f, -0.2f};
    sample.dPdv = {0.2f, 0.7f, 0.1f};
    const Mat3 m{0.8f, -0.6f, 0.0f, 0.6f, 0.8f, 0.0f, 0.0f, 0.0f, 2.0f};
    const Vec3 d{0.3f, -0.7f, 0.2f};
    for (const VectorSpace space : {VectorSpace::AbsoluteTangent, VectorSpace::RelativeTangent,
                                    VectorSpace::Object, VectorSpace::World}) {
        const Vec3 value = encodeVectorDisplacement(space, d, sample, m);
        CHECK(length(decodeVectorDisplacement(space, value, sample, m) - d) < 1e-5f);
    }
    // Absolute tangent: an orthonormal frame, right-handed times the sign.
    const OrthonormalFrame f = absoluteTangentFrame(sample.frame);
    CHECK(std::fabs(length(f.tangent) - 1.0f) < 1e-6f);
    CHECK(std::fabs(dot(f.tangent, f.normal)) < 1e-6f);
    CHECK(length(f.bitangent - cross(f.normal, f.tangent) * -1.0f) < 1e-6f);
}

TEST_CASE("Scalar displacement is the signed distance along the normal with midpoint and scale",
          "[bake][disp]") {
    const MultiresMesh mesh = displacedPlane(testing::uvPlane(4, kSize));
    MapRequest raw;
    raw.kind = MapKind::Displacement;
    MapRequest shifted = raw;
    shifted.midpoint = 0.5f;
    shifted.scale = 2.0f;
    MapRequest normalised = raw;
    normalised.normalise = true;
    const BakeResult result = bakeLevels(mesh, {raw, shifted, normalised});
    float largest = 0.0f;
    for (uint32_t y = 0; y < 16; ++y) {
        for (uint32_t x = 0; x < 16; ++x) {
            largest = std::max(largest, std::fabs(linearField(texelPoint(x, y, 16)).z));
        }
    }
    CHECK(std::fabs(result.maps[2].scale - 0.5f / largest) < 1e-3f);
    CHECK(result.maps[2].midpoint == 0.5f);
    for (uint32_t y = 0; y < 16; ++y) {
        for (uint32_t x = 0; x < 16; ++x) {
            const float h = linearField(texelPoint(x, y, 16)).z;
            CHECK(std::fabs(result.maps[0].tiles[0].texel(x, y)[0] - h) < 2e-5f);
            CHECK(std::fabs(result.maps[1].tiles[0].texel(x, y)[0] - (0.5f + 2.0f * h)) < 4e-5f);
            CHECK(std::fabs(result.maps[2].tiles[0].texel(x, y)[0] - (0.5f + h * result.maps[2].scale)) <
                  1e-4f);
        }
    }
}

TEST_CASE("A sphere baked from a perfectly round sphere has a flat normal map", "[bake][normal]") {
    MultiresMesh mesh(testing::uvQuadSphere(8));
    for (int l = 0; l < 2; ++l) {
        mesh.addLevel();
    }
    const MultiresLevel& top = mesh.levelData(2);
    std::vector<uint32_t> vertices(top.smoothed.size());
    std::vector<Vec3> round(top.smoothed.size());
    for (uint32_t v = 0; v < vertices.size(); ++v) {
        vertices[v] = v;
        round[v] = normalize(top.smoothed[v]);
    }
    REQUIRE(mesh.setPositions(2, vertices, round));
    BakeInput input;
    BakeSettings settings;
    std::string error;
    REQUIRE(levelsInput(mesh, 0, 2, input, settings, error));
    settings.width = settings.height = 64;
    MapRequest normalMap;
    normalMap.kind = MapKind::TangentNormal;
    MapRequest objectMap;
    objectMap.kind = MapKind::ObjectNormal;
    settings.maps = {normalMap, objectMap};
    const BakeResult subdivision = bakeMaps(input, settings);
    REQUIRE(subdivision.ok);
    REQUIRE(subdivision.method == Method::Subdivision);

    // The same through ray casting: a separate, finer round sphere.
    Mesh fine = testing::uvQuadSphere(32);
    for (Vec3& p : fine.positions) {
        p = normalize(p);
    }
    BakeInput separate{input.target, &fine};
    const BakeResult rays = bakeMaps(separate, settings);
    REQUIRE(rays.ok);
    CHECK(rays.method == Method::RayCasting);
    CHECK_FALSE(rays.note.empty());
    CHECK(rays.misses == 0);

    for (const BakeResult* result : {&subdivision, &rays}) {
        const BakedTile& tangent = result->maps[0].tiles[0];
        const BakedTile& object = result->maps[1].tiles[0];
        float worst = 0.0f;
        double sum = 0.0;
        uint32_t count = 0;
        float worstObject = 0.0f;
        for (uint32_t y = 0; y < 64; ++y) {
            for (uint32_t x = 0; x < 64; ++x) {
                if (tangent.coverageAt(x, y) != Coverage::Surface) {
                    continue;
                }
                const float* t = tangent.texel(x, y);
                const float off = length(Vec3{t[0], t[1], t[2]} - Vec3{0.5f, 0.5f, 1.0f});
                worst = std::max(worst, off);
                sum += off;
                ++count;
                // Object space: the colour is the radial direction of the point it shows.
                const float* o = object.texel(x, y);
                const Vec3 n{2 * o[0] - 1, 2 * o[1] - 1, 2 * o[2] - 1};
                worstObject = std::max(worstObject, std::fabs(length(n) - 1.0f));
            }
        }
        // The smoothed base is not quite round, so its normals lean off the radius: about
        // 0.85 degrees on average (0.0075 in colour) and 2 degrees at most for this base,
        // four times as much for a base half as dense (the lean is geometry, not error).
        CHECK(worst < 0.02f);
        CHECK(sum / count < 0.01);
        CHECK(worstObject < 0.01f);
    }
}

TEST_CASE("Ray casting picks the closest or the furthest hit within the search distance", "[bake][rays]") {
    const Mesh target = testing::uvPlane(2, 1.0f);
    // Two source sheets over the target: one above at +above, one below at -below.
    const auto sheets = [](float above, float below) {
        Mesh source = testing::uvPlane(1, 3.0f);
        Mesh lower = testing::uvPlane(1, 3.0f);
        for (Vec3& p : source.positions) {
            p = p + Vec3{-1.0f, -1.0f, above};
        }
        const uint32_t offset = source.vertexCount();
        for (const Vec3& p : lower.positions) {
            source.positions.push_back(p + Vec3{-1.0f, -1.0f, -below});
        }
        source.addFace({offset + 0, offset + 1, offset + 3, offset + 2});
        source.uvs.clear();
        return source;
    };
    MapRequest height;
    height.kind = MapKind::Displacement;
    const auto bake = [&](const Mesh& source, SampleChoice choice, float distance) {
        BakeSettings settings;
        settings.method = Method::RayCasting;
        settings.smoothTarget = false;
        settings.searchDistance = distance;
        settings.choice = choice;
        settings.width = settings.height = 4;
        settings.maps = {height};
        BakeResult result = bakeMaps({&target, &source}, settings);
        REQUIRE(result.ok);
        return result;
    };
    const Mesh nearBelow = sheets(0.1f, 0.05f);
    const Mesh nearAbove = sheets(0.1f, 0.2f);
    struct Case {
        const Mesh* source;
        SampleChoice choice;
        float expected;
    };
    for (const Case c :
         {Case{&nearBelow, SampleChoice::Closest, -0.05f}, Case{&nearAbove, SampleChoice::Closest, 0.1f},
          Case{&nearAbove, SampleChoice::FurthestOutside, 0.1f},
          Case{&nearAbove, SampleChoice::FurthestInside, -0.2f},
          Case{&nearBelow, SampleChoice::FurthestOutside, 0.1f}}) {
        const BakeResult result = bake(*c.source, c.choice, 0.5f);
        CHECK(result.misses == 0);
        for (const float value : result.maps[0].tiles[0].pixels()) {
            CHECK(std::fabs(value - c.expected) < 1e-5f);
        }
    }
    // Beyond the search distance: every sample misses and reads "no detail".
    const BakeResult missed = bake(nearAbove, SampleChoice::Closest, 0.01f);
    CHECK(missed.misses == missed.samples);
    CHECK(missed.samples == 16);
    for (const float value : missed.maps[0].tiles[0].pixels()) {
        CHECK(value == 0.0f);
    }
    // Best guess when no distance is given: enough to reach both sheets.
    const BakeResult guessed = bake(nearAbove, SampleChoice::FurthestInside, 0.0f);
    CHECK(guessed.searchDistance >= 0.2f);
    CHECK(guessed.misses == 0);
}

TEST_CASE("The Subdivision method needs the subdivided target's topology", "[bake][rays]") {
    const MultiresMesh mesh = displacedPlane(testing::uvPlane(4, kSize));
    BakeInput input;
    BakeSettings settings;
    std::string error;
    REQUIRE(levelsInput(mesh, 0, 2, input, settings, error));
    settings.width = settings.height = 8;
    settings.maps = {vectorMap(VectorSpace::Object)};
    settings.smoothSteps = 1; // one level short of the source
    const BakeResult result = bakeMaps(input, settings);
    REQUIRE(result.ok);
    CHECK(result.method == Method::RayCasting);
    CHECK_FALSE(result.note.empty());
    CHECK_FALSE(levelsInput(mesh, 2, 1, input, settings, error));
}
