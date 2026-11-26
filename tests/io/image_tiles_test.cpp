// A map as one image or a UDIM tile set, read within a memory budget (io/image/image_tiles.h;
// Displacement Map -> Sculpt Layer, ADR-031).

#include "io/image/image_io.h"
#include "io/image/image_tiles.h"
#include "temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>
#include <system_error>

using namespace cumadh;

namespace {

Image greyImage(int size, PixelType type, float value) {
    std::string error;
    std::optional<Image> image = Image::create(size, size, 1, type, error);
    REQUIRE(image);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            image->setSample(x, y, 0, value);
        }
    }
    return std::move(*image);
}

// A fresh folder, removed when the test ends.
struct TempFolder {
    std::filesystem::path path = test::uniqueTempPath("cumadh_tiles", "");
    TempFolder() { std::filesystem::create_directories(path); }
    ~TempFolder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

} // namespace

TEST_CASE("A single image is tile 1001 and a pattern reads every tile", "[io][udim][tiles]") {
    TempFolder folder;
    REQUIRE(io::writeImage(folder.path / "disp.1001.png", greyImage(8, PixelType::UInt16, 0.25f)).empty());
    REQUIRE(io::writeImage(folder.path / "disp.1003.exr", greyImage(4, PixelType::Float32, 0.5f)).empty());

    const io::ImageTilesResult single = io::readImageTiles(folder.path / "disp.1003.exr");
    REQUIRE(single.ok());
    REQUIRE(single.tiles.size() == 1);
    CHECK(single.tiles[0].udim == kFirstUdim);

    const io::ImageTilesResult set = io::readImageTiles(folder.path / "disp.<UDIM>.png");
    REQUIRE(set.ok());
    REQUIRE(set.tiles.size() == 1); // the EXR is not a tile of the PNG set
    CHECK(set.tiles[0].image.type() == PixelType::UInt16);
    CHECK(set.bytes == 8 * 8 * 2);

    REQUIRE(io::writeImage(folder.path / "disp.1002.png", greyImage(8, PixelType::UInt8, 0.5f)).empty());
    const io::ImageTilesResult two = io::readImageTiles(folder.path / "disp.<UDIM>.png");
    REQUIRE(two.ok());
    REQUIRE(two.tiles.size() == 2);
    CHECK(two.tiles[0].udim == 1001);
    CHECK(two.tiles[1].udim == 1002);
    CHECK(two.bytes == 8 * 8 * 2 + 8 * 8);
}

TEST_CASE("A map over its memory budget is refused before its pixels are read", "[io][udim][tiles]") {
    TempFolder folder;
    REQUIRE(io::writeImage(folder.path / "vdm.1001.exr", greyImage(64, PixelType::Float32, 0.1f)).empty());
    REQUIRE(io::writeImage(folder.path / "vdm.1002.exr", greyImage(64, PixelType::Float32, 0.2f)).empty());
    const uint64_t needed = 2 * 64 * 64 * 4;
    const io::ImageTilesResult refused = io::readImageTiles(folder.path / "vdm.<UDIM>.exr", needed - 1);
    CHECK_FALSE(refused.ok());
    CHECK(refused.tiles.empty());
    CHECK(refused.bytes == needed);
    CHECK(refused.error.find("memory") != std::string::npos);
    CHECK(io::readImageTiles(folder.path / "vdm.<UDIM>.exr", needed).ok());
}

TEST_CASE("Missing, empty and corrupt maps are refused with a reason", "[io][udim][tiles]") {
    TempFolder folder;
    CHECK_FALSE(io::readImageTiles(folder.path / "none.exr").ok());
    const io::ImageTilesResult noTiles = io::readImageTiles(folder.path / "none.<UDIM>.exr");
    CHECK_FALSE(noTiles.ok());
    CHECK(noTiles.error.find("no tile") != std::string::npos);
    REQUIRE(test::writeFile(folder.path / "broken.1001.png", "\x89PNG\r\n\x1a\n not really"));
    const io::ImageTilesResult broken = io::readImageTiles(folder.path / "broken.<UDIM>.png");
    CHECK_FALSE(broken.ok());
    CHECK(broken.tiles.empty());
    CHECK_FALSE(broken.error.empty());
}
