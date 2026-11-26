#pragma once

// Alpha images for the headless tests: the default stamp and stencil libraries
// (assets/, CUMADH_ASSETS_DIR) give the names, and tests/data/alphas holds decoded copies
// (binary PGM, written by tools/gen_stamps.py and checked by its --check) of the images
// the golden fixtures use, so the tests replay with the pixels the app decodes from the
// PNGs while the core links no image codec.

#include "sculpt/alpha_image.h"
#include "sculpt/alpha_library.h"
#include "sculpt/stroke_fixture.h"
#include "sculpt_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace cumadh::sculpt::test {

// A binary PGM (P5, 8-bit) as an alpha image, or null.
inline std::shared_ptr<const AlphaImage> readPgm(const std::filesystem::path& path) {
    const std::string data = readText(path);
    std::istringstream header(data);
    std::string magic;
    int width = 0;
    int height = 0;
    int maximum = 0;
    header >> magic >> width >> height >> maximum;
    if (magic != "P5" || maximum != 255 || width <= 0 || height <= 0) {
        return nullptr;
    }
    const auto start = static_cast<std::size_t>(header.tellg()) + 1; // one whitespace byte
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (data.size() != start + count) {
        return nullptr;
    }
    std::vector<uint8_t> samples(data.begin() + static_cast<std::ptrdiff_t>(start), data.end());
    std::string error;
    std::optional<AlphaImage> image = AlphaImage::fromBytes(width, height, samples, error);
    return image ? std::make_shared<const AlphaImage>(std::move(*image)) : nullptr;
}

// The default library's image called `name`, from its decoded copy; null if either is
// missing.
inline std::shared_ptr<const AlphaImage> goldenAlpha(AlphaKind kind, const std::string& name) {
    const std::string folder = kind == AlphaKind::Stamp ? "stamps" : "stencils";
    std::string error;
    const std::optional<AlphaLibrary> library =
        loadAlphaFolder(std::filesystem::path(CUMADH_ASSETS_DIR) / folder, kind, error);
    const AlphaEntry* entry = library ? library->find(name) : nullptr;
    if (entry == nullptr) {
        return nullptr;
    }
    const std::filesystem::path copy =
        repoRoot() / "tests" / "data" / "alphas" / folder / entry->file.filename().replace_extension(".pgm");
    return readPgm(copy);
}

// Resolves a fixture's stamp and stencil from the decoded copies (REQUIREs success).
inline void resolveGoldenAlphas(StrokeFixture& fixture) {
    std::string error;
    const bool resolved = resolveFixtureAlphas(fixture, goldenAlpha, error);
    INFO(error);
    REQUIRE(resolved);
}

// A width x height image whose texels are `value(x, y)` bytes.
template <typename Value>
std::shared_ptr<const AlphaImage> makeAlpha(int width, int height, Value value) {
    std::vector<uint8_t> samples;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            samples.push_back(static_cast<uint8_t>(value(x, y)));
        }
    }
    std::string error;
    std::optional<AlphaImage> image = AlphaImage::fromBytes(width, height, samples, error);
    REQUIRE(image.has_value());
    return std::make_shared<const AlphaImage>(std::move(*image));
}

} // namespace cumadh::sculpt::test
