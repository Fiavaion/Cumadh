// Image-based lighting prepared on the CPU (render/ibl.h, ADR-018): spherical-harmonic
// irradiance, the GGX prefilter, the split-sum BRDF table, half floats.

#include "core/image/image.h"
#include "render/half.h"
#include "render/ibl.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <numbers>

using Catch::Matchers::WithinAbs;
using cumadh::Vec2;
using cumadh::Vec3;
using namespace cumadh::render;

namespace {

constexpr double kPi = std::numbers::pi;

// Normals spread over the sphere.
std::vector<Vec3> someNormals() {
    std::vector<Vec3> normals;
    for (int i = 0; i < 40; ++i) {
        const float u = (i + 0.5f) / 40.0f;
        const float v = std::fmod(i * 0.618034f, 1.0f);
        normals.push_back(directionOfEquirect(u, v));
    }
    normals.push_back({0.0f, 1.0f, 0.0f});
    normals.push_back({0.0f, -1.0f, 0.0f});
    return normals;
}

// The GGX BRDF's split-sum terms by brute force: the directional albedo integrated over
// the hemisphere on a fine (theta, phi) grid, F0 = 0 gives B, F0 = 1 gives A + B.
// An independent check of integrateBrdf's importance sampling.
Vec2 bruteForceBrdf(double nDotV, double roughness) {
    const double alpha = std::max(roughness * roughness, 1e-4);
    const double a2 = alpha * alpha;
    const double vx = std::sqrt(1.0 - nDotV * nDotV);
    const double vz = nDotV;
    const int thetaSteps = 1200;
    const int phiSteps = 600; // over [0, pi]: the integrand is symmetric in phi
    double a = 0.0;
    double b = 0.0;
    for (int i = 0; i < thetaSteps; ++i) {
        const double theta = (i + 0.5) * (kPi / 2.0) / thetaSteps;
        const double nDotL = std::cos(theta);
        const double sinTheta = std::sin(theta);
        for (int j = 0; j < phiSteps; ++j) {
            const double phi = (j + 0.5) * kPi / phiSteps;
            const double lx = sinTheta * std::cos(phi);
            const double ly = sinTheta * std::sin(phi);
            double hx = lx + vx;
            double hy = ly;
            double hz = nDotL + vz;
            const double length = std::sqrt(hx * hx + hy * hy + hz * hz);
            hx /= length;
            hy /= length;
            hz /= length;
            const double nDotH = hz;
            const double vDotH = vx * hx + vz * hz;
            const double d = nDotH * nDotH * (a2 - 1.0) + 1.0;
            const double distribution = a2 / (kPi * d * d);
            const double visibility = 0.5 / (nDotL * std::sqrt(nDotV * nDotV * (1.0 - a2) + a2) +
                                             nDotV * std::sqrt(nDotL * nDotL * (1.0 - a2) + a2));
            const double fresnel = std::pow(1.0 - vDotH, 5.0);
            const double dOmega = sinTheta * (kPi / 2.0 / thetaSteps) * (kPi / phiSteps) * 2.0; // both halves
            const double f = distribution * visibility * nDotL * dOmega;
            a += f * (1.0 - fresnel);
            b += f * fresnel;
        }
    }
    return {static_cast<float>(a), static_cast<float>(b)};
}

} // namespace

TEST_CASE("Half floats: exact values and rounding", "[render][ibl]") {
    CHECK(floatToHalf(0.0f) == 0x0000);
    CHECK(floatToHalf(-0.0f) == 0x8000);
    CHECK(floatToHalf(1.0f) == 0x3C00);
    CHECK(floatToHalf(-2.0f) == 0xC000);
    CHECK(floatToHalf(65504.0f) == 0x7BFF);
    CHECK(floatToHalf(1e6f) == 0x7C00);                  // beyond the range: infinity
    CHECK(floatToHalf(5.96046448e-8f) == 1);             // the smallest subnormal
    CHECK(floatToHalf(1.0f + 1.0f / 4096.0f) == 0x3C00); // below half an ulp: down
    CHECK(floatToHalf(1.0f + 3.0f / 2048.0f) == 0x3C02); // a tie: to even (up here)
    CHECK(floatToHalf(1.0f + 1.0f / 2048.0f) == 0x3C00); // a tie: to even (down here)
    for (const float value : {0.5f, 0.1f, 3.14159f, 1e-5f, 1000.0f, -0.75f}) {
        const float back = halfToFloat(floatToHalf(value));
        CHECK_THAT(back, WithinAbs(value, std::abs(value) * 1e-3f + 1e-7f));
    }
    for (uint32_t h = 0; h < 0x7C00; h += 7) { // every finite half survives the round trip
        CHECK(floatToHalf(halfToFloat(static_cast<uint16_t>(h))) == h);
    }
}

TEST_CASE("IBL: the equirectangular mapping", "[render][ibl]") {
    float u = 0.0f;
    float v = 0.0f;
    equirectOfDirection({0.0f, 0.0f, -1.0f}, u, v); // -Z is the image's centre
    CHECK_THAT(u, WithinAbs(0.5f, 1e-6f));
    CHECK_THAT(v, WithinAbs(0.5f, 1e-6f));
    equirectOfDirection({1.0f, 0.0f, 0.0f}, u, v); // +X a quarter to the right
    CHECK_THAT(u, WithinAbs(0.75f, 1e-6f));
    equirectOfDirection({0.0f, 1.0f, 0.0f}, u, v); // the zenith on row 0
    CHECK_THAT(v, WithinAbs(0.0f, 1e-6f));
    for (const Vec3& d : someNormals()) {
        equirectOfDirection(d, u, v);
        const Vec3 back = directionOfEquirect(u, v);
        CHECK_THAT(cumadh::dot(back, d), WithinAbs(1.0f, 1e-5f));
    }
}

TEST_CASE("IBL: the irradiance of a constant environment is the constant", "[render][ibl]") {
    const Vec3 radiance{0.25f, 1.5f, 3.0f};
    const ShCoefficients sh =
        irradianceCoefficients(projectRadiance(constantEnvironment(256, 128, radiance)));
    for (const Vec3& n : someNormals()) {
        const Vec3 e = evaluateSh(sh, n);
        CHECK_THAT(e.x, WithinAbs(radiance.x, 3e-4f));
        CHECK_THAT(e.y, WithinAbs(radiance.y, 3e-4f));
        CHECK_THAT(e.z, WithinAbs(radiance.z, 3e-4f));
    }
    // Only Y00 carries it.
    for (std::size_t i = 1; i < sh.size(); ++i) {
        CHECK_THAT(sh[i].y, WithinAbs(0.0f, 3e-4f));
    }
}

TEST_CASE("IBL: the irradiance of a linear sky matches the cosine convolution", "[render][ibl]") {
    // L(w) = 1 + w.y: irradiance / pi = 1 + (2/3) n.y (the cosine lobe convolved with a
    // linear function scales it by 2/3).
    cumadh::render::EquirectImage sky = constantEnvironment(256, 128, {});
    for (int y = 0; y < sky.height; ++y) {
        for (int x = 0; x < sky.width; ++x) {
            const Vec3 d = directionOfEquirect((x + 0.5f) / sky.width, (y + 0.5f) / sky.height);
            sky.texels[static_cast<std::size_t>(y) * sky.width + x] = Vec3{1.0f, 1.0f, 1.0f} * (1.0f + d.y);
        }
    }
    const ShCoefficients sh = irradianceCoefficients(projectRadiance(sky));
    for (const Vec3& n : someNormals()) {
        CHECK_THAT(evaluateSh(sh, n).x, WithinAbs(1.0f + 2.0f / 3.0f * n.y, 2e-3f));
    }
}

TEST_CASE("IBL: prefiltering a constant environment leaves it constant at every roughness", "[render][ibl]") {
    const Vec3 radiance{0.5f, 2.0f, 0.125f};
    const auto maps = prepareEnvironment(constantEnvironment(128, 64, radiance), 64, 32);
    REQUIRE(maps->specularLevels.size() == kSpecularLevels);
    CHECK(maps->width == 64);
    CHECK(maps->height == 32);
    for (int level = 0; level < kSpecularLevels; ++level) {
        const std::vector<uint16_t>& texels = maps->specularLevels[static_cast<std::size_t>(level)];
        const std::size_t expected =
            static_cast<std::size_t>(std::max(1, 64 >> level)) * std::max(1, 32 >> level) * 4;
        REQUIRE(texels.size() == expected);
        for (std::size_t i = 0; i < texels.size(); i += 4) {
            CHECK_THAT(halfToFloat(texels[i]), WithinAbs(radiance.x, 2e-3f));
            CHECK_THAT(halfToFloat(texels[i + 1]), WithinAbs(radiance.y, 4e-3f));
            CHECK_THAT(halfToFloat(texels[i + 2]), WithinAbs(radiance.z, 1e-3f));
            CHECK(halfToFloat(texels[i + 3]) == 1.0f);
        }
    }
}

TEST_CASE("IBL: a rough prefilter blurs a bright spot that a mirror keeps sharp", "[render][ibl]") {
    cumadh::render::EquirectImage sky = constantEnvironment(128, 64, {});
    sky.texels[32 * 128 + 64] = {1000.0f, 1000.0f, 1000.0f}; // a sun at the -Z horizon
    const std::vector<cumadh::render::EquirectImage> mips = equirectMips(sky);
    const Vec3 atSun = directionOfEquirect(64.5f / 128, 32.5f / 64);
    const Vec3 away = directionOfEquirect(80.5f / 128, 32.5f / 64); // 45 degrees off
    const float sharpAtSun = prefilterGgx(mips, atSun, 0.05f, 256).x;
    const float roughAtSun = prefilterGgx(mips, atSun, 0.9f, 256).x;
    const float sharpAway = prefilterGgx(mips, away, 0.05f, 256).x;
    const float roughAway = prefilterGgx(mips, away, 0.9f, 256).x;
    CHECK(sharpAtSun > roughAtSun);
    CHECK(roughAway > sharpAway);
    CHECK_THAT(sharpAway, WithinAbs(0.0f, 1e-3f));
}

TEST_CASE("IBL: the BRDF table matches a brute-force integration", "[render][ibl]") {
    for (const float nDotV : {0.2f, 0.5f, 0.9f}) {
        for (const float roughness : {0.3f, 0.6f, 1.0f}) {
            const Vec2 sampled = integrateBrdf(nDotV, roughness, 2048);
            const Vec2 reference = bruteForceBrdf(nDotV, roughness);
            INFO("N.V " << nDotV << ", roughness " << roughness);
            CHECK_THAT(sampled.x, WithinAbs(reference.x, 0.01f));
            CHECK_THAT(sampled.y, WithinAbs(reference.y, 0.01f));
        }
    }
}

TEST_CASE("IBL: the BRDF table conserves energy and a mirror reflects all of it", "[render][ibl]") {
    for (int i = 0; i < 16; ++i) {
        for (int j = 0; j < 16; ++j) {
            const Vec2 ab = integrateBrdf((i + 0.5f) / 16, (j + 0.5f) / 16, 256);
            CHECK(ab.x >= 0.0f);
            CHECK(ab.y >= 0.0f);
            CHECK(ab.x + ab.y <= 1.0f + 1e-3f);
        }
    }
    const Vec2 mirror = integrateBrdf(0.8f, 0.02f, 256);
    CHECK_THAT(mirror.x + mirror.y, WithinAbs(1.0f, 5e-3f));
    CHECK(mirror.y < 0.01f); // little Fresnel gain at near-normal incidence
}

TEST_CASE("IBL: the BRDF texture holds the table at texel centres", "[render][ibl]") {
    const std::vector<uint16_t> lut = brdfLut(8, 128);
    REQUIRE(lut.size() == 8u * 8u * 2u);
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            const Vec2 expected = integrateBrdf((column + 0.5f) / 8, (row + 0.5f) / 8, 128);
            const std::size_t i = (static_cast<std::size_t>(row) * 8 + column) * 2;
            CHECK_THAT(halfToFloat(lut[i]), WithinAbs(expected.x, 1e-3f));
            CHECK_THAT(halfToFloat(lut[i + 1]), WithinAbs(expected.y, 1e-3f));
        }
    }
}

TEST_CASE("IBL: environment images are decoded and reduced", "[render][ibl]") {
    std::string error;
    std::optional<cumadh::Image> srgb =
        cumadh::Image::create(8, 4, 3, cumadh::PixelType::UInt8, error, cumadh::ColorSpace::Srgb);
    REQUIRE(srgb);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 8; ++x) {
            for (int c = 0; c < 3; ++c) {
                srgb->setSample(x, y, c, 188.0f / 255.0f); // about 0.5 in linear light
            }
        }
    }
    const auto decoded = equirectFromImage(*srgb, 4, error);
    REQUIRE(decoded);
    CHECK(decoded->width == 4); // halved to fit 4
    CHECK(decoded->height == 2);
    CHECK_THAT(decoded->at(1, 1).y, WithinAbs(0.5029f, 1e-3f));

    std::optional<cumadh::Image> square = cumadh::Image::create(8, 8, 1, cumadh::PixelType::Float32, error);
    REQUIRE(square);
    CHECK_FALSE(equirectFromImage(*square, 1024, error));
    CHECK(error.find("twice as wide") != std::string::npos);
}
