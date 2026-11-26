// The default studio environment Cumadh ships (assets/environments/studio.exr, written by
// tools/gen_environment.py with its own EXR writer; ADR-018) reads through io/image as the
// lit viewport needs it.

#include "io/image/image_io.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <numbers>

TEST_CASE("Default environment: a linear float RGB panorama with bright softboxes", "[io][image]") {
    const std::filesystem::path path =
        std::filesystem::path(CUMADH_ASSETS_DIR) / "environments" / "studio.exr";
    const cumadh::io::ImageReadResult read = cumadh::io::readImage(path);
    INFO(read.error);
    REQUIRE(read.ok());
    const cumadh::Image& image = read.image;
    CHECK(image.width() == 512);
    CHECK(image.height() == 256);
    CHECK(image.channels() == 3);
    CHECK(image.type() == cumadh::PixelType::Float32);
    CHECK(image.colorSpace() == cumadh::ColorSpace::Linear);
    float darkest = 1e9f;
    float brightest = 0.0f;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            for (int c = 0; c < 3; ++c) {
                const float v = image.sample(x, y, c);
                REQUIRE(std::isfinite(v));
                darkest = std::min(darkest, v);
                brightest = std::max(brightest, v);
            }
        }
    }
    CHECK(darkest > 0.05f);  // no black: every direction lights a little
    CHECK(brightest > 5.0f); // the key softbox
    // The key softbox, towards (-0.55, 0.55, 0.65): u = 0.5 + atan2(x, -z) / 2pi, v = acos(y) / pi.
    const float length = std::sqrt(0.55f * 0.55f * 2.0f + 0.65f * 0.65f);
    const float u = 0.5f + std::atan2(-0.55f, -0.65f) / (2.0f * std::numbers::pi_v<float>);
    const float v = std::acos(0.55f / length) / std::numbers::pi_v<float>;
    const int x = static_cast<int>(u * image.width());
    const int y = static_cast<int>(v * image.height());
    CHECK(image.sample(x, y, 0) > 5.0f);
    CHECK(image.sample(x, y, 0) > image.sample(x, y, 2)); // warm
}
