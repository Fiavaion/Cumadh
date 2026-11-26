// UDIM tile numbers (core/image/udim.h), the one home of the numbering that io, bake and
// paint use: the tests below also check each of them agrees with it.

#include "bake/baked_tile.h"
#include "core/image/udim.h"
#include "io/image/udim.h"
#include "paint/uv_raster.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>

using cumadh::UdimCoordinates;

TEST_CASE("UDIM: tile numbers are 1001 + u + 10 v", "[core][udim]") {
    CHECK(cumadh::udimTile(0, 0) == 1001);
    CHECK(cumadh::udimTile(1, 0) == 1002);
    CHECK(cumadh::udimTile(9, 0) == 1010);
    CHECK(cumadh::udimTile(0, 1) == 1011);
    CHECK(cumadh::udimTile(3, 2) == 1024);
    CHECK(cumadh::udimTile(8, 899) == 9999);
    CHECK_FALSE(cumadh::udimTile(9, 899)); // 10000: five digits
    CHECK_FALSE(cumadh::udimTile(10, 0));
    CHECK_FALSE(cumadh::udimTile(-1, 0));
    CHECK_FALSE(cumadh::udimTile(0, 900));
    CHECK_FALSE(cumadh::udimTile(0, -1));

    for (int tile = cumadh::kFirstUdim; tile <= cumadh::kLastUdim; ++tile) {
        const std::optional<UdimCoordinates> square = cumadh::udimCoordinates(tile);
        REQUIRE(square);
        REQUIRE(cumadh::udimTile(square->u, square->v) == tile);
    }
    CHECK(cumadh::udimCoordinates(1010) == UdimCoordinates{9, 0});
    CHECK(cumadh::udimCoordinates(1011) == UdimCoordinates{0, 1});
    CHECK(cumadh::udimCoordinates(9999) == UdimCoordinates{8, 899});
    CHECK_FALSE(cumadh::udimCoordinates(1000));
    CHECK_FALSE(cumadh::udimCoordinates(10000));
}

TEST_CASE("UDIM: io bake and paint number tiles as core does", "[core][udim]") {
    // A file name, a baked tile and a paint texel all name the tile core numbers.
    for (const UdimCoordinates square :
         {UdimCoordinates{0, 0}, UdimCoordinates{9, 0}, UdimCoordinates{3, 2}, UdimCoordinates{8, 899}}) {
        const int tile = square.number();
        REQUIRE(cumadh::udimTile(square.u, square.v) == tile);
        CHECK(cumadh::io::udimTilePath("t.<UDIM>.exr", tile).string() ==
              "t." + std::to_string(tile) + ".exr");
        std::string error;
        const std::optional<cumadh::bake::BakedTile> baked =
            cumadh::bake::BakedTile::create(square, 4, 4, 1, error);
        REQUIRE(baked);
        CHECK(baked->tile.number() == tile);
        const cumadh::Vec2 centre{static_cast<float>(square.u) + 0.5f, static_cast<float>(square.v) + 0.5f};
        CHECK(cumadh::paint::udimOf(centre) == tile);
        // Texel (0, 0) of the tile is its top-left corner in UV space.
        const cumadh::Vec2 corner = cumadh::paint::toUv({0.0f, 0.0f}, tile, 512);
        CHECK(corner.x == static_cast<float>(square.u));
        CHECK(corner.y == static_cast<float>(square.v + 1));
    }
    CHECK(cumadh::paint::udimOf({10.5f, 0.5f}) == 0);
}
