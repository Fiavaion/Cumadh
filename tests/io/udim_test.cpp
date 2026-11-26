// UDIM tile names and tile set discovery (io/image/udim.h; the numbering is
// core/image/udim.h, tests/core/image/udim_test.cpp).

#include "io/image/udim.h"
#include "temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

TEST_CASE("UDIM: a pattern names its tiles", "[io][udim]") {
    CHECK(cumadh::io::isUdimPattern("maps/skin.<UDIM>.exr"));
    CHECK_FALSE(cumadh::io::isUdimPattern("maps/skin.1001.exr"));
    CHECK_FALSE(cumadh::io::isUdimPattern("maps/skin.<UDIM>.<UDIM>.exr"));
    CHECK_FALSE(cumadh::io::isUdimPattern("<UDIM>/skin.exr")); // only the file name counts
    CHECK(cumadh::io::udimTilePath("maps/skin.<UDIM>.exr", 1012) ==
          std::filesystem::path("maps/skin.1012.exr"));
    CHECK(cumadh::io::udimTilePath("<UDIM>_disp.tif", 1001) == std::filesystem::path("1001_disp.tif"));
}

TEST_CASE("UDIM: discovery lists a set's tiles in tile order and nothing else", "[io][udim]") {
    const std::filesystem::path folder = cumadh::test::uniqueTempPath("cumadh_udim", "");
    std::filesystem::create_directories(folder);
    for (const char* name : {"skin.1011.exr", "skin.1001.exr", "skin.1002.exr", "skin.9999.exr",
                             // Not tiles of skin.<UDIM>.exr:
                             "skin.1000.exr", "skin.10011.exr", "skin.101.exr", "skin.abcd.exr",
                             "skin.1003.tif", "skin.1004.exr.tmp", "other.1005.exr", "skin_1006.exr"}) {
        REQUIRE(cumadh::test::writeFile(folder / name, "x"));
    }
    std::filesystem::create_directory(folder / "skin.1007.exr"); // a folder, not a file

    std::string error;
    const auto tiles = cumadh::io::findUdimTiles(folder / "skin.<UDIM>.exr", error);
    INFO(error);
    REQUIRE(tiles);
    REQUIRE(tiles->size() == 4);
    CHECK((*tiles)[0].tile == 1001);
    CHECK((*tiles)[1].tile == 1002);
    CHECK((*tiles)[2].tile == 1011);
    CHECK((*tiles)[3].tile == 9999);
    CHECK((*tiles)[2].path == folder / "skin.1011.exr");

    const auto none = cumadh::io::findUdimTiles(folder / "bump.<UDIM>.exr", error);
    REQUIRE(none);
    CHECK(none->empty());

    CHECK_FALSE(cumadh::io::findUdimTiles(folder / "skin.1001.exr", error));
    CHECK(error.find("<UDIM>") != std::string::npos);
    CHECK_FALSE(cumadh::io::findUdimTiles(folder / "missing" / "skin.<UDIM>.exr", error));
    CHECK(error.find("cannot list") != std::string::npos);
    std::filesystem::remove_all(folder);
}
