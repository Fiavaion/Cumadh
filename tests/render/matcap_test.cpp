// The procedural matcap library (MUDBOX_PARITY §10 "Matcap (with library)").

#include "render/matcap.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <set>
#include <string>

using cumadh::render::generateMatcap;
using cumadh::render::kMatcapStyles;
using cumadh::render::MatcapImage;
using cumadh::render::MatcapStyle;

namespace {

struct Texel {
    int r, g, b, a;
    int brightness() const { return r + g + b; }
    bool operator==(const Texel&) const = default;
};

Texel texelAt(const MatcapImage& image, uint32_t column, uint32_t row) {
    const uint8_t* t = &image.rgba[(static_cast<std::size_t>(row) * image.size + column) * 4];
    return {t[0], t[1], t[2], t[3]};
}

// FNV-1a over the bytes: a fingerprint of a whole image.
uint64_t fingerprint(const MatcapImage& image) {
    uint64_t hash = 14695981039346656037ull;
    for (const uint8_t byte : image.rgba) {
        hash = (hash ^ byte) * 1099511628211ull;
    }
    return hash;
}

} // namespace

TEST_CASE("Matcap: every style has its size, is opaque and deterministic", "[render][matcap]") {
    for (const MatcapStyle style : kMatcapStyles) {
        INFO(cumadh::render::matcapId(style));
        const MatcapImage image = generateMatcap(style, 64);
        REQUIRE(image.size == 64);
        REQUIRE(image.rgba.size() == 64u * 64u * 4u);
        for (std::size_t i = 3; i < image.rgba.size(); i += 4) {
            REQUIRE(image.rgba[i] == 255);
        }
        CHECK(generateMatcap(style, 64).rgba == image.rgba);
    }
}

TEST_CASE("Matcap: the styles are different pictures", "[render][matcap]") {
    std::set<uint64_t> seen;
    for (const MatcapStyle style : kMatcapStyles) {
        seen.insert(fingerprint(generateMatcap(style, 64)));
    }
    CHECK(seen.size() == kMatcapStyles.size());
}

TEST_CASE("Matcap: ids are stable and round-trip; unknown ids give clay", "[render][matcap]") {
    std::set<std::string> ids;
    for (const MatcapStyle style : kMatcapStyles) {
        const std::string id = cumadh::render::matcapId(style);
        ids.insert(id);
        CHECK(cumadh::render::matcapFromId(id) == style);
    }
    CHECK(ids.size() == kMatcapStyles.size());
    CHECK(std::string(cumadh::render::matcapId(MatcapStyle::Clay)) == "clay");
    CHECK(cumadh::render::matcapFromId("no such matcap") == MatcapStyle::Clay);
    CHECK(cumadh::render::matcapFromId("") == MatcapStyle::Clay);
}

TEST_CASE("Matcap: clay is lit from the upper left, darker below, never black", "[render][matcap]") {
    const MatcapImage image = generateMatcap(MatcapStyle::Clay, 128);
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

TEST_CASE("Matcap: each style reads as described", "[render][matcap]") {
    const auto centreOf = [](MatcapStyle style) { return texelAt(generateMatcap(style, 128), 64, 64); };
    const Texel wax = centreOf(MatcapStyle::RedWax);
    CHECK(wax.r > 2 * wax.g);
    CHECK(wax.r > 2 * wax.b);
    const Texel porcelain = centreOf(MatcapStyle::Porcelain);
    const Texel slate = centreOf(MatcapStyle::Slate);
    CHECK(porcelain.brightness() > centreOf(MatcapStyle::Clay).brightness());
    CHECK(slate.brightness() < centreOf(MatcapStyle::Clay).brightness());
    CHECK(slate.b > slate.r); // blue-grey
    // Cavity: more contrast between the lit upper left and the shadowed lower right than clay.
    const auto spread = [](MatcapStyle style) {
        const MatcapImage image = generateMatcap(style, 128);
        return texelAt(image, 40, 40).brightness() - texelAt(image, 100, 100).brightness();
    };
    CHECK(spread(MatcapStyle::Cavity) > spread(MatcapStyle::Clay));
}

TEST_CASE("Matcap: outside the disc repeats the rim, in every style", "[render][matcap]") {
    for (const MatcapStyle style : kMatcapStyles) {
        INFO(cumadh::render::matcapId(style));
        const MatcapImage image = generateMatcap(style, 128);
        // Texels outside the unit disc on one diagonal all take the rim's colour there.
        const Texel corner = texelAt(image, 127, 127);
        const Texel outside = texelAt(image, 115, 115); // radius 1.14, also outside
        CHECK(corner == outside);
        const Texel otherCorner = texelAt(image, 0, 0);
        const Texel otherOutside = texelAt(image, 12, 12);
        CHECK(otherCorner == otherOutside);
    }
    // The clay's rim is never black (filtering at the disc's edge).
    const MatcapImage clay = generateMatcap(MatcapStyle::Clay, 128);
    CHECK(texelAt(clay, 127, 127).brightness() > 3 * 20);
}
