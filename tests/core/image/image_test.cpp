// The core image type (core/image/image.h, ADR-015): limits, sample access and
// conversion between sample types.

#include "core/image/image.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <limits>
#include <string>

using cumadh::ColorSpace;
using cumadh::Image;
using cumadh::PixelType;

TEST_CASE("Image: create checks the size, channels and bytes", "[core][image]") {
    std::string error;
    const std::optional<Image> image = Image::create(3, 2, 4, PixelType::UInt16, error, ColorSpace::Srgb);
    REQUIRE(image);
    CHECK(image->width() == 3);
    CHECK(image->height() == 2);
    CHECK(image->channels() == 4);
    CHECK(image->type() == PixelType::UInt16);
    CHECK(image->colorSpace() == ColorSpace::Srgb);
    REQUIRE(image->uint16Samples() != nullptr);
    CHECK(image->uint16Samples()->size() == 24);
    CHECK(image->uint8Samples() == nullptr);
    CHECK(image->floatSamples() == nullptr);

    CHECK_FALSE(Image::create(0, 2, 1, PixelType::UInt8, error));
    CHECK(error.find("pixels on each side") != std::string::npos);
    CHECK_FALSE(Image::create(Image::kMaxSide + 1, 1, 1, PixelType::UInt8, error));
    CHECK_FALSE(Image::create(2, 2, 0, PixelType::UInt8, error));
    CHECK_FALSE(Image::create(2, 2, 5, PixelType::UInt8, error));
    CHECK(error.find("1 to 4 channels") != std::string::npos);
    // 32768^2 RGBA floats is 16 GiB: refused before anything is allocated.
    CHECK_FALSE(Image::create(Image::kMaxSide, Image::kMaxSide, 4, PixelType::Float32, error));
    CHECK(error.find("over 4 GiB") != std::string::npos);
    CHECK(Image().empty());
}

TEST_CASE("Image: samples read as [0, 1] and quantise with rounding and clamping", "[core][image]") {
    std::string error;
    std::optional<Image> bytes = Image::create(2, 1, 1, PixelType::UInt8, error);
    REQUIRE(bytes);
    bytes->setSample(0, 0, 0, 0.5f);
    CHECK((*bytes->uint8Samples())[0] == 128); // 127.5 rounds away from zero
    bytes->setSample(1, 0, 0, 2.0f);
    CHECK((*bytes->uint8Samples())[1] == 255);
    bytes->setSample(1, 0, 0, -1.0f);
    CHECK((*bytes->uint8Samples())[1] == 0);
    bytes->setSample(1, 0, 0, std::numeric_limits<float>::quiet_NaN());
    CHECK((*bytes->uint8Samples())[1] == 0);
    CHECK(bytes->sample(0, 0, 0) == 128.0f / 255.0f);

    std::optional<Image> words = Image::create(1, 1, 2, PixelType::UInt16, error);
    REQUIRE(words);
    words->setSample(0, 0, 1, 1.0f);
    CHECK((*words->uint16Samples())[1] == 65535);
    CHECK(words->sample(0, 0, 1) == 1.0f);

    std::optional<Image> floats = Image::create(1, 1, 3, PixelType::Float32, error);
    REQUIRE(floats);
    floats->setSample(0, 0, 2, -7.25f);
    CHECK(floats->sample(0, 0, 2) == -7.25f);
    CHECK(floats->index(0, 0, 2) == 2);
}

TEST_CASE("Image: converting 16-bit to float and back keeps every value", "[core][image]") {
    std::string error;
    std::optional<Image> words = Image::create(256, 256, 1, PixelType::UInt16, error, ColorSpace::Srgb);
    REQUIRE(words);
    for (uint32_t i = 0; i < 65536; ++i) {
        (*words->uint16Samples())[i] = static_cast<uint16_t>(i);
    }
    const std::optional<Image> floats = words->converted(PixelType::Float32, error);
    REQUIRE(floats);
    CHECK(floats->colorSpace() == ColorSpace::Srgb);
    const std::optional<Image> back = floats->converted(PixelType::UInt16, error);
    REQUIRE(back);
    CHECK(*back == *words);
    CHECK_FALSE(*floats == *words);
}

TEST_CASE("Image: equality compares bits", "[core][image]") {
    std::string error;
    std::optional<Image> a = Image::create(1, 1, 1, PixelType::Float32, error);
    REQUIRE(a);
    Image b = *a;
    CHECK(*a == b);
    b.setSample(0, 0, 0, -0.0f);
    CHECK_FALSE(*a == b); // -0 is not +0
    b.setSample(0, 0, 0, 0.0f);
    b.setColorSpace(ColorSpace::Srgb);
    CHECK_FALSE(*a == b);
}
