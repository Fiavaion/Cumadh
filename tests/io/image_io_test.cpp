// Image files through OpenImageIO (io/image/image_io.h, ADR-015): bit-exact round trips
// of float EXR and 16-bit PNG and TIFF, half EXR, the colour space tag, and errors on
// missing, corrupt and truncated files.

#include "io/image/image_io.h"
#include "temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

using cumadh::ColorSpace;
using cumadh::Image;
using cumadh::PixelType;
using cumadh::io::ExrCompression;
using cumadh::io::ExrPixel;
using cumadh::io::ImageWriteOptions;
using cumadh::test::TempFile;

namespace {

// Random samples covering the type's whole range; floats include negatives, values far
// outside [0, 1], subnormals, -0 and the largest finite float.
Image randomImage(int width, int height, int channels, PixelType type, ColorSpace space, uint32_t seed) {
    std::string error;
    std::optional<Image> image = Image::create(width, height, channels, type, error, space);
    REQUIRE(image);
    std::mt19937 rng(seed);
    if (auto* bytes = image->uint8Samples()) {
        for (uint8_t& s : *bytes) {
            s = static_cast<uint8_t>(rng());
        }
    } else if (auto* words = image->uint16Samples()) {
        for (uint16_t& s : *words) {
            s = static_cast<uint16_t>(rng());
        }
    } else {
        std::vector<float>& floats = *image->floatSamples();
        std::uniform_real_distribution<float> value(-1000.0f, 1000.0f);
        for (float& s : floats) {
            s = value(rng);
        }
        floats[0] = -0.0f;
        floats[1] = std::numeric_limits<float>::denorm_min();
        floats[2] = std::numeric_limits<float>::max();
        floats[3] = 1e-30f;
    }
    return *image;
}

std::string readBytes(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

void requireRoundTrip(const Image& image, std::string_view extension, const ImageWriteOptions& options = {}) {
    const TempFile file("cumadh_image", extension);
    REQUIRE(cumadh::io::writeImage(file.path(), image, options).empty());
    CHECK_FALSE(std::filesystem::exists(std::filesystem::path(file.path()) += ".tmp"));
    const cumadh::io::ImageReadResult read = cumadh::io::readImage(file.path());
    INFO(read.error);
    REQUIRE(read.ok());
    CHECK(read.image.type() == image.type());
    CHECK(read.image.channels() == image.channels());
    CHECK(read.image == image);
}

} // namespace

TEST_CASE("Image files: float EXR round-trips bit for bit, ZIP and PIZ", "[io][image]") {
    for (const int channels : {1, 2, 3, 4}) {
        INFO(channels << " channels");
        const Image image =
            randomImage(37, 23, channels, PixelType::Float32, ColorSpace::Linear, 11u + channels);
        requireRoundTrip(image, ".exr", {ExrPixel::Float, ExrCompression::Zip});
        requireRoundTrip(image, ".exr", {ExrPixel::Float, ExrCompression::Piz});
    }
}

// The displacement import picks its map type from this (QA 2026-10).
TEST_CASE("Image files: the channel count is read from the header", "[io][image]") {
    for (const auto& [channels, extension] :
         {std::pair{1, ".exr"}, std::pair{3, ".exr"}, std::pair{4, ".png"}}) {
        INFO(channels << " channels, " << extension);
        const TempFile file("cumadh_image", extension);
        const PixelType type = std::string_view(extension) == ".png" ? PixelType::UInt8 : PixelType::Float32;
        REQUIRE(cumadh::io::writeImage(file.path(), randomImage(8, 4, channels, type, ColorSpace::Linear, 3u))
                    .empty());
        CHECK(cumadh::io::readImageChannelCount(file.path()) == channels);
    }
    CHECK(cumadh::io::readImageChannelCount("cumadh_no_such_image_4f1c.exr") == 0);
}

TEST_CASE("Image files: a half EXR holds halves and reads back as floats", "[io][image]") {
    // Multiples of 1/1024 up to 2 are exact halves; 1/3 is not and rounds to the nearest.
    std::string error;
    std::optional<Image> image = Image::create(64, 32, 3, PixelType::Float32, error);
    REQUIRE(image);
    std::vector<float>& floats = *image->floatSamples();
    for (std::size_t i = 0; i < floats.size(); ++i) {
        floats[i] = static_cast<float>(i % 2048) / 1024.0f;
    }
    requireRoundTrip(*image, ".exr", {ExrPixel::Half, ExrCompression::Piz});

    floats[0] = 1.0f / 3.0f;
    const TempFile file("cumadh_half", ".exr");
    REQUIRE(cumadh::io::writeImage(file.path(), *image, {ExrPixel::Half, ExrCompression::Zip}).empty());
    const cumadh::io::ImageReadResult read = cumadh::io::readImage(file.path());
    REQUIRE(read.ok());
    CHECK(read.image.type() == PixelType::Float32);
    const float third = (*read.image.floatSamples())[0];
    CHECK(third != 1.0f / 3.0f);
    CHECK(std::fabs(third - 1.0f / 3.0f) < 1.0f / 2048.0f); // half has 11 significant bits
    // A half file is smaller than the float one.
    const TempFile full("cumadh_full", ".exr");
    REQUIRE(cumadh::io::writeImage(full.path(), *image, {ExrPixel::Float, ExrCompression::Zip}).empty());
    CHECK(std::filesystem::file_size(file.path()) < std::filesystem::file_size(full.path()));
}

TEST_CASE("Image files: 16-bit PNG and TIFF round-trip bit for bit", "[io][image]") {
    for (const int channels : {1, 2, 3, 4}) {
        INFO(channels << " channels");
        const Image words =
            randomImage(41, 17, channels, PixelType::UInt16, ColorSpace::Srgb, 100u + channels);
        requireRoundTrip(words, ".png");
        requireRoundTrip(words, ".tif");
        const Image bytes =
            randomImage(41, 17, channels, PixelType::UInt8, ColorSpace::Srgb, 200u + channels);
        requireRoundTrip(bytes, ".png");
        requireRoundTrip(bytes, ".tiff");
    }
}

TEST_CASE("Image files: float TIFF round-trips bit for bit", "[io][image]") {
    requireRoundTrip(randomImage(29, 31, 4, PixelType::Float32, ColorSpace::Linear, 7), ".tif");
    requireRoundTrip(randomImage(29, 31, 1, PixelType::Float32, ColorSpace::Linear, 8), ".tif");
}

TEST_CASE("Image files: the colour space tag survives a write and a read", "[io][image]") {
    for (const ColorSpace space : {ColorSpace::Linear, ColorSpace::Srgb}) {
        INFO("sRGB " << (space == ColorSpace::Srgb));
        requireRoundTrip(randomImage(8, 8, 3, PixelType::UInt16, space, 1), ".png");
        requireRoundTrip(randomImage(8, 8, 3, PixelType::UInt8, space, 2), ".png");
        requireRoundTrip(randomImage(8, 8, 3, PixelType::Float32, space, 3), ".exr");
        requireRoundTrip(randomImage(8, 8, 3, PixelType::Float32, space, 5), ".tif");
    }
    requireRoundTrip(randomImage(8, 8, 3, PixelType::UInt16, ColorSpace::Srgb, 4), ".tif");
    // TIFF has no linear tag: an untagged integer TIFF counts as sRGB (image_io.h).
    const Image linearWords = randomImage(8, 8, 3, PixelType::UInt16, ColorSpace::Linear, 6);
    const TempFile file("cumadh_linear", ".tif");
    REQUIRE(cumadh::io::writeImage(file.path(), linearWords).empty());
    const cumadh::io::ImageReadResult read = cumadh::io::readImage(file.path());
    REQUIRE(read.ok());
    CHECK(read.image.colorSpace() == ColorSpace::Srgb);
}

TEST_CASE("Image files: JPEG is 8-bit grey or RGB, lossy", "[io][image]") {
    std::string error;
    std::optional<Image> image = Image::create(32, 32, 3, PixelType::UInt8, error, ColorSpace::Srgb);
    REQUIRE(image);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            image->setSample(x, y, 0, static_cast<float>(x) / 31.0f);
            image->setSample(x, y, 1, static_cast<float>(y) / 31.0f);
            image->setSample(x, y, 2, 0.5f);
        }
    }
    const TempFile file("cumadh_jpeg", ".jpg");
    REQUIRE(cumadh::io::writeImage(file.path(), *image).empty());
    const cumadh::io::ImageReadResult read = cumadh::io::readImage(file.path());
    REQUIRE(read.ok());
    CHECK(read.image.type() == PixelType::UInt8);
    CHECK(read.image.channels() == 3);
    float worst = 0.0f;
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            for (int c = 0; c < 3; ++c) {
                worst = std::max(worst, std::fabs(read.image.sample(x, y, c) - image->sample(x, y, c)));
            }
        }
    }
    CHECK(worst < 0.05f);
    const Image rgba = randomImage(4, 4, 4, PixelType::UInt8, ColorSpace::Srgb, 9);
    CHECK(cumadh::io::writeImage(file.path(), rgba).find("JPEG holds 8-bit grey or RGB") !=
          std::string::npos);
}

TEST_CASE("Image files: a file is recognised by its content, not its name", "[io][image]") {
    const Image image = randomImage(9, 5, 2, PixelType::UInt16, ColorSpace::Srgb, 77);
    const TempFile png("cumadh_named", ".png");
    REQUIRE(cumadh::io::writeImage(png.path(), image).empty());
    const TempFile misnamed("cumadh_misnamed", ".exr");
    std::filesystem::copy_file(png.path(), misnamed.path());
    const cumadh::io::ImageReadResult read = cumadh::io::readImage(misnamed.path());
    INFO(read.error);
    REQUIRE(read.ok());
    CHECK(read.image == image);
}

TEST_CASE("Image files: a path with non-ASCII characters works", "[io][image]") {
    const Image image = randomImage(6, 6, 1, PixelType::Float32, ColorSpace::Linear, 5);
    const std::filesystem::path folder = cumadh::test::uniqueTempPath("cumadh_image_dir", "");
    std::filesystem::create_directories(folder);
    const std::filesystem::path path = folder / std::filesystem::path(u8"Cumadh áó alpha.exr");
    CHECK(cumadh::io::writeImage(path, image).empty());
    const cumadh::io::ImageReadResult read = cumadh::io::readImage(path);
    INFO(read.error);
    CHECK(read.ok());
    CHECK(read.image == image);
    std::filesystem::remove_all(folder);
}

TEST_CASE("Image files: missing, corrupt and truncated files are errors naming the file", "[io][image]") {
    const TempFile missing("cumadh_missing", ".png");
    cumadh::io::ImageReadResult read = cumadh::io::readImage(missing.path());
    CHECK_FALSE(read.ok());
    CHECK(read.error.find("no such file") != std::string::npos);
    CHECK(read.image.empty());

    const TempFile garbage("cumadh_garbage", ".exr");
    REQUIRE(cumadh::test::writeFile(garbage.path(), "this is not an image, whatever its name says"));
    read = cumadh::io::readImage(garbage.path());
    CHECK_FALSE(read.ok());
    CHECK(read.error.find("cumadh_garbage") != std::string::npos);
    CHECK(read.image.empty());

    // Each format cut short: the header survives, most of the pixels do not.
    const Image image = randomImage(64, 64, 4, PixelType::UInt16, ColorSpace::Srgb, 3);
    const Image floats = randomImage(64, 64, 4, PixelType::Float32, ColorSpace::Linear, 4);
    for (const std::string_view extension : {".png", ".tif", ".exr"}) {
        INFO(extension);
        const TempFile whole("cumadh_whole", extension);
        REQUIRE(cumadh::io::writeImage(whole.path(), extension == ".exr" ? floats : image).empty());
        const std::string bytes = readBytes(whole.path());
        REQUIRE(bytes.size() > 400);
        const TempFile cut("cumadh_truncated", extension);
        REQUIRE(cumadh::test::writeFile(cut.path(), std::string_view(bytes).substr(0, bytes.size() / 3)));
        read = cumadh::io::readImage(cut.path());
        CHECK_FALSE(read.ok());
        CHECK(read.error.find("cumadh_truncated") != std::string::npos);
        CHECK(read.image.empty());
    }
}

TEST_CASE("Image files: writes refuse what the format cannot hold, and fail cleanly", "[io][image]") {
    const Image floats = randomImage(4, 4, 3, PixelType::Float32, ColorSpace::Linear, 1);
    const TempFile png("cumadh_float", ".png");
    CHECK(cumadh::io::writeImage(png.path(), floats).find("PNG holds 8-bit or 16-bit") != std::string::npos);
    CHECK_FALSE(std::filesystem::exists(png.path()));

    const TempFile unknown("cumadh_unknown", ".bmp");
    CHECK(cumadh::io::writeImage(unknown.path(), floats).find("must end in .exr") != std::string::npos);
    CHECK(cumadh::io::writeImage(png.path(), Image()).find("empty") != std::string::npos);

    const std::filesystem::path nowhere = cumadh::test::uniqueTempPath("cumadh_no_folder", "") / "image.exr";
    const std::string error = cumadh::io::writeImage(nowhere, floats);
    CHECK_FALSE(error.empty());
    CHECK_FALSE(std::filesystem::exists(nowhere));
    CHECK(cumadh::io::isImageFileExtension("a/b.TIFF"));
    CHECK_FALSE(cumadh::io::isImageFileExtension("a/b.gif"));
}
