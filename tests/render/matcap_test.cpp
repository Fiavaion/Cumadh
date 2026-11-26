// The procedural default matcap.

#include "render/matcap.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>

using cumadh::render::MatcapImage;

namespace {

struct Texel {
    int r, g, b, a;
    int brightness() const { return r + g + b; }
};

Texel texelAt(const MatcapImage& image, uint32_t column, uint32_t row) {
    const uint8_t* t = &image.rgba[(static_cast<std::size_t>(row) * image.size + column) * 4];
    return {t[0], t[1], t[2], t[3]};
}

} // namespace

TEST_CASE("Matcap: size, opacity and determinism", "[render][matcap]") {
    const MatcapImage image = cumadh::render::generateClayMatcap(64);
    REQUIRE(image.size == 64);
    REQUIRE(image.rgba.size() == 64u * 64u * 4u);
    for (std::size_t i = 3; i < image.rgba.size(); i += 4) {
        REQUIRE(image.rgba[i] == 255);
    }
    CHECK(cumadh::render::generateClayMatcap(64).rgba == image.rgba);
}

TEST_CASE("Matcap: lit from the upper left, darker below, never black", "[render][matcap]") {
    const MatcapImage image = cumadh::render::generateClayMatcap(128);
    const Texel upperLeft = texelAt(image, 40, 40);
    const Texel centre = texelAt(image, 64, 64);
    const Texel bottom = texelAt(image, 64, 120);
    const Texel lowerRight = texelAt(image, 100, 100);
    CHECK(upperLeft.brightness() > lowerRight.brightness());
    CHECK(centre.brightness() > bottom.brightness());
    CHECK(bottom.brightness() > 3 * 20); // the fill and rim keep the shadow side visible
    // A warm clay: red above blue in the lit area.
    CHECK(centre.r > centre.b);
}

TEST_CASE("Matcap: outside the disc repeats the rim", "[render][matcap]") {
    const MatcapImage image = cumadh::render::generateClayMatcap(128);
    // Texels outside the unit disc on one diagonal all take the rim's colour there, and
    // it is not black.
    const Texel corner = texelAt(image, 127, 127);
    const Texel outside = texelAt(image, 115, 115); // radius 1.14, also outside
    CHECK(corner.brightness() > 3 * 20);
    CHECK(corner.r == outside.r);
    CHECK(corner.g == outside.g);
    CHECK(corner.b == outside.b);
}
