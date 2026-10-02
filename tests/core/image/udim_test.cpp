// UDIM tile numbers (core/image/udim.h), the one home of the numbering that io, bake and
// paint use: the tests below also check each of them agrees with it.

#include "bake/baked_tile.h"
#include "core/image/udim.h"
#include "io/image/udim.h"
#include "paint/uv_raster.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>

using cre::UdimCoordinates;

TEST_CASE("UDIM: tile numbers are 1001 + u + 10 v", "[core][udim]") {
    CHECK(cre::udimTile(0, 0) == 1001);
    CHECK(cre::udimTile(1, 0) == 1002);
    CHECK(cre::udimTile(9, 0) == 1010);
    CHECK(cre::udimTile(0, 1) == 1011);
    CHECK(cre::udimTile(3, 2) == 1024);
    CHECK(cre::udimTile(8, 899) == 9999);
    CHECK_FALSE(cre::udimTile(9, 899)); // 10000: five digits
    CHECK_FALSE(cre::udimTile(10, 0));
    CHECK_FALSE(cre::udimTile(-1, 0));
    CHECK_FALSE(cre::udimTile(0, 900));
    CHECK_FALSE(cre::udimTile(0, -1));

    for (int tile = cre::kFirstUdim; tile <= cre::kLastUdim; ++tile) {
        const std::optional<UdimCoordinates> square = cre::udimCoordinates(tile);
        REQUIRE(square);
        REQUIRE(cre::udimTile(square->u, square->v) == tile);
    }
    CHECK(cre::udimCoordinates(1010) == UdimCoordinates{9, 0});
    CHECK(cre::udimCoordinates(1011) == UdimCoordinates{0, 1});
    CHECK(cre::udimCoordinates(9999) == UdimCoordinates{8, 899});
    CHECK_FALSE(cre::udimCoordinates(1000));
    CHECK_FALSE(cre::udimCoordinates(10000));
}

TEST_CASE("UDIM: io bake and paint number tiles as core does", "[core][udim]") {
    // A file name, a baked tile and a paint texel all name the tile core numbers.
    for (const UdimCoordinates square :
         {UdimCoordinates{0, 0}, UdimCoordinates{9, 0}, UdimCoordinates{3, 2}, UdimCoordinates{8, 899}}) {
        const int tile = square.number();
        REQUIRE(cre::udimTile(square.u, square.v) == tile);
        CHECK(cre::io::udimTilePath("t.<UDIM>.exr", tile).string() == "t." + std::to_string(tile) + ".exr");
        std::string error;
        const std::optional<cre::bake::BakedTile> baked =
            cre::bake::BakedTile::create(square, 4, 4, 1, error);
        REQUIRE(baked);
        CHECK(baked->tile.number() == tile);
        const cre::Vec2 centre{static_cast<float>(square.u) + 0.5f, static_cast<float>(square.v) + 0.5f};
        CHECK(cre::paint::udimOf(centre) == tile);
        // Texel (0, 0) of the tile is its top-left corner in UV space.
        const cre::Vec2 corner = cre::paint::toUv({0.0f, 0.0f}, tile, 512);
        CHECK(corner.x == static_cast<float>(square.u));
        CHECK(corner.y == static_cast<float>(square.v + 1));
    }
    CHECK(cre::paint::udimOf({10.5f, 0.5f}) == 0);
}
