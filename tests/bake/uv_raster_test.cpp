// Texel rasterisation of the target's UV layout (src/bake/uv_raster.h), UDIM tiles and
// edge padding (src/bake/baked_tile.h).

#include "bake/baked_tile.h"
#include "bake/target_surface.h"
#include "bake/uv_raster.h"
#include "bake_test_meshes.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace cumadh;
using namespace cumadh::bake;

namespace {

TargetSurface flatSurface(const Mesh& mesh) {
    TargetSurface surface;
    std::string error;
    REQUIRE(buildTargetSurface(mesh, 0, true, surface, error));
    return surface;
}

// The UV of a texel sample, interpolated from its triangle's corners.
Vec2 sampleUV(const TargetSurface& surface, const TexelSample& s) {
    Vec2 uv{};
    const float w[3] = {s.bary.x, s.bary.y, s.bary.z};
    for (int i = 0; i < 3; ++i) {
        uv = uv + surface.mesh.uvs[surface.triangles.corners[std::size_t{s.triangle} * 3 + i]] * w[i];
    }
    return uv;
}

} // namespace

TEST_CASE("A full-tile quad covers every texel with n x n samples at the sub-texel centres",
          "[bake][raster]") {
    const TargetSurface surface = flatSurface(testing::uvPlane(1, 1.0f));
    const TileRaster raster(surface, {0, 0}, 8, 4);
    for (const uint32_t n : {1u, 2u, 4u}) {
        for (uint32_t y = 0; y < 4; ++y) {
            for (uint32_t x = 0; x < 8; ++x) {
                std::vector<TexelSample> samples;
                REQUIRE(raster.texelSamples(x, y, n, samples));
                REQUIRE(samples.size() == n * n);
                // Sample (i, j) sits at (x + (i + 0.5) / n, y + (j + 0.5) / n); row 0 is the top (v near 1).
                const Vec2 first = sampleUV(surface, samples.front());
                CHECK(std::fabs(first.x - (x + 0.5f / n) / 8.0f) < 1e-6f);
                CHECK(std::fabs(first.y - (1.0f - (y + 0.5f / n) / 4.0f)) < 1e-6f);
            }
        }
    }
}

TEST_CASE("A sliver thinner than a texel still covers the texels it crosses", "[bake][raster]") {
    // One triangle along v = 0.5 a tenth of a texel high, between texel centres' rows.
    Mesh sliver;
    sliver.positions = {{0, 0, 0}, {1, 0, 0}, {1, 0.01f, 0}};
    sliver.addFace({0, 1, 2});
    sliver.uvs = {{0.0f, 0.5f}, {1.0f, 0.5f}, {1.0f, 0.5125f}};
    const TargetSurface surface = flatSurface(sliver);
    const TileRaster raster(surface, {0, 0}, 8, 8);
    // Row 3 is v in [0.5, 0.625]: no texel centre of row 3 is inside, but the sliver crosses it.
    std::size_t covered = 0;
    for (uint32_t x = 0; x < 8; ++x) {
        std::vector<TexelSample> samples;
        if (raster.texelSamples(x, 3, 1, samples)) {
            ++covered;
            REQUIRE(samples.size() == 1);
            const Vec2 uv = sampleUV(surface, samples[0]);
            CHECK(uv.y >= 0.5f - 1e-6f); // a point of the sliver
            CHECK(uv.y <= 0.5125f + 1e-6f);
        }
    }
    CHECK(covered == 8);
    std::vector<TexelSample> none;
    CHECK_FALSE(raster.texelSamples(0, 0, 2, none));
    CHECK(none.empty());
}

TEST_CASE("Overlapping UV triangles resolve to the first triangle", "[bake][raster]") {
    Mesh twice = testing::uvPlane(1, 1.0f);
    twice.addFace({0, 1, 3, 2});
    twice.uvs.insert(twice.uvs.end(), twice.uvs.begin(), twice.uvs.begin() + 4);
    const TargetSurface surface = flatSurface(twice);
    const TileRaster raster(surface, {0, 0}, 4, 4);
    std::vector<TexelSample> samples;
    REQUIRE(raster.texelSamples(1, 1, 2, samples));
    for (const TexelSample& s : samples) {
        CHECK(s.triangle < 2); // the first face's fan triangles
    }
}

TEST_CASE("UDIM tiles are found from the UVs and rasterised separately", "[bake][raster][udim]") {
    Mesh mesh = testing::uvPlane(1, 1.0f, 1.0f, 0.0f);        // tile 1002
    const Mesh upper = testing::uvPlane(1, 1.0f, 0.0f, 1.0f); // tile 1011
    const uint32_t offset = mesh.vertexCount();
    mesh.positions.insert(mesh.positions.end(), upper.positions.begin(), upper.positions.end());
    mesh.addFace({offset + 0, offset + 1, offset + 3, offset + 2});
    mesh.uvs.insert(mesh.uvs.end(), upper.uvs.begin(), upper.uvs.end());
    const TargetSurface surface = flatSurface(mesh);
    const std::vector<UdimCoordinates> tiles = tilesTouched(surface);
    REQUIRE(tiles.size() == 2);
    CHECK(tiles[0].number() == 1002);
    CHECK(tiles[1].number() == 1011);
    CHECK(udimCoordinates(1011) == UdimCoordinates{0, 1});
    const TileRaster first(surface, tiles[0], 4, 4);
    const TileRaster second(surface, tiles[1], 4, 4);
    std::vector<TexelSample> samples;
    REQUIRE(first.texelSamples(0, 0, 1, samples));
    CHECK(samples[0].triangle < 2);
    samples.clear();
    REQUIRE(second.texelSamples(3, 3, 1, samples));
    CHECK(samples[0].triangle >= 2);
    // Tile 1001 holds neither.
    const TileRaster empty(surface, {0, 0}, 4, 4);
    samples.clear();
    CHECK_FALSE(empty.texelSamples(2, 2, 1, samples));
}

namespace {

BakedTile blankTile(uint32_t width, uint32_t height) {
    std::string error;
    std::optional<BakedTile> tile = BakedTile::create({0, 0}, width, height, 1, error);
    REQUIRE(tile);
    return std::move(*tile);
}

} // namespace

TEST_CASE("A baked tile is a linear float image with its coverage", "[bake][padding]") {
    std::string error;
    const std::optional<BakedTile> tile = BakedTile::create({1, 2}, 5, 3, 3, error);
    REQUIRE(tile);
    CHECK(tile->image.type() == PixelType::Float32);
    CHECK(tile->image.colorSpace() == ColorSpace::Linear);
    CHECK(tile->image.width() == 5);
    CHECK(tile->image.height() == 3);
    CHECK(tile->pixels().size() == 5u * 3u * 3u);
    CHECK(tile->coverage.size() == 15u);
    CHECK(tile->tile.number() == 1022);
    // The texel accessor and the image agree on the layout.
    BakedTile written = *tile;
    written.texel(4, 2)[1] = 7.0f;
    CHECK(written.image.sample(4, 2, 1) == 7.0f);
    // What Image refuses, a tile refuses, with the reason.
    CHECK_FALSE(BakedTile::create({0, 0}, 4, 4, 5, error));
    CHECK_FALSE(error.empty());
}

TEST_CASE("Edge padding fills n texels around the surface with its neighbours' mean", "[bake][padding]") {
    for (const uint32_t passes : {0u, 1u, 2u}) {
        BakedTile image = blankTile(9, 9);
        image.texel(4, 4)[0] = 3.0f;
        image.coverage[image.texelIndex(4, 4)] = Coverage::Surface;
        padTile(image, passes);
        for (uint32_t y = 0; y < 9; ++y) {
            for (uint32_t x = 0; x < 9; ++x) {
                const uint32_t distance = std::max(x > 4 ? x - 4 : 4 - x, y > 4 ? y - 4 : 4 - y);
                const bool filled = distance <= passes;
                CHECK((image.coverageAt(x, y) != Coverage::Empty) == filled);
                CHECK(image.texel(x, y)[0] == (filled ? 3.0f : 0.0f));
            }
        }
    }
    // Two values: a padded texel between them takes their mean.
    BakedTile image = blankTile(3, 1);
    image.texel(0, 0)[0] = 1.0f;
    image.texel(2, 0)[0] = 2.0f;
    image.coverage[0] = image.coverage[2] = Coverage::Surface;
    padTile(image, 1);
    CHECK(image.texel(1, 0)[0] == 1.5f);
    CHECK(image.coverageAt(1, 0) == Coverage::Padding);
}
