// Tiled textures, channel stacks and their incremental composite (paint/tiled_texture.h,
// paint/channel_stack.h; ADR-019).

#include "paint/channel_stack.h"
#include "paint_test_support.h"

#include "core/math/worker_pool.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <random>

namespace cumadh::paint {
namespace {

using test::compositeIsFull;

TEST_CASE("Tiled texture: tiles are allocated on first write and listed in key order", "[paint][tiles]") {
    TiledTexture texture(defaultFormat(PaintChannel::Diffuse), 1024);
    CHECK(texture.tilesPerSide() == 16);
    CHECK(texture.find({1001, 3}) == nullptr);
    CHECK(texture.keys().empty());
    Tile& a = texture.obtain({1002, 7});
    Tile& b = texture.obtain({1001, 200});
    CHECK(&texture.obtain({1002, 7}) == &a); // allocated once
    CHECK(a.isZero());
    b.store(0, {1.0f, 1.0f, 1.0f, 1.0f});
    const std::vector<TileKey> keys = texture.keys();
    REQUIRE(keys.size() == 2);
    CHECK(keys[0] == TileKey{1001, 200});
    CHECK(keys[1] == TileKey{1002, 7});
    CHECK(texture.udims() == std::vector<int>{1001, 1002});
    CHECK(texture.texel(1001, (200 % 16) * 64, (200 / 16) * 64).a == 1.0f);
    texture.put({1002, 7}, nullptr);
    CHECK(texture.find({1002, 7}) == nullptr);
    CHECK(texture.udims() == std::vector<int>{1001});
    CHECK_THROWS(texture.obtain({1000, 0}));
    CHECK_THROWS(texture.obtain({1001, 256}));
}

TEST_CASE("Tiled texture: content equality treats a missing tile as zero", "[paint][tiles]") {
    TiledTexture a(defaultFormat(PaintChannel::Gloss), 512);
    TiledTexture b(defaultFormat(PaintChannel::Gloss), 512);
    a.obtain({1001, 4}); // allocated, still zero
    CHECK(sameContent(a, b));
    b.obtain({1001, 5}).store(9, {0.5f, 0.5f, 0.5f, 1.0f});
    CHECK_FALSE(sameContent(a, b));
    CHECK_FALSE(sameContent(a, TiledTexture(defaultFormat(PaintChannel::Bump), 512)));
}

TEST_CASE("Tiled texture: sides are powers of two from 512 to 8192", "[paint][tiles]") {
    CHECK(TiledTexture::validSide(512));
    CHECK(TiledTexture::validSide(8192));
    CHECK_FALSE(TiledTexture::validSide(256));
    CHECK_FALSE(TiledTexture::validSide(16384));
    CHECK_FALSE(TiledTexture::validSide(3000));
    CHECK_THROWS(TiledTexture(TextureFormat{PixelType::UInt16, 4, ColorSpace::Srgb}, 512));
}

TEST_CASE("Channels: every channel has an id and a valid default format", "[paint][tiles]") {
    for (const PaintChannel channel : allPaintChannels()) {
        std::string error;
        CHECK(validFormat(defaultFormat(channel), error));
        CHECK(paintChannelFromId(paintChannelId(channel)) == channel);
    }
    CHECK(defaultFormat(PaintChannel::Diffuse) == TextureFormat{PixelType::UInt8, 4, ColorSpace::Srgb});
    CHECK(defaultFormat(PaintChannel::Bump) == TextureFormat{PixelType::Float32, 2, ColorSpace::Linear});
    CHECK(defaultFormat(PaintChannel::Normal).type == PixelType::UInt16);
}

TEST_CASE("Channel stack: layer ids are unique and layer operations refuse what they cannot do",
          "[paint][layers]") {
    ChannelStack stack(PaintChannel::Diffuse, 512);
    const uint32_t a = stack.addLayer("A");
    const uint32_t b = stack.addLayer("B");
    CHECK(a != b);
    CHECK(stack.indexOf(b) == 1u);
    CHECK(stack.moveLayer(b, 0));
    CHECK(stack.indexOf(b) == 0u);
    CHECK(stack.setLocked(a, true));
    CHECK_FALSE(stack.acceptsPaint(a));
    CHECK(stack.setVisible(b, false));
    CHECK_FALSE(stack.acceptsPaint(b));
    CHECK(stack.removeLayer(a));
    CHECK_FALSE(stack.removeLayer(a));
    CHECK(stack.addLayer("C") > b); // ids never come back
    PaintLayer clash{b, "clash", 1.0f, true, false, BlendMode::Normal, TiledTexture(stack.format(), 512)};
    CHECK_FALSE(stack.insertLayer(std::move(clash), 0));
    CHECK(stack.setOpacity(b, 2.0f));
    CHECK(stack.layer(b)->opacity == 1.0f);
}

// Writes `count` random texels into random tiles of a layer, marking them dirty as a
// stroke does.
void scribble(ChannelStack& stack, uint32_t layer, std::mt19937& random, int count) {
    std::uniform_int_distribution<uint32_t> tile(0, 15);
    std::uniform_int_distribution<int> texel(0, kTileTexels - 1);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (int i = 0; i < count; ++i) {
        const TileKey key{random() % 2 == 0 ? 1001 : 1002, tile(random)};
        stack.layer(layer)->texels.obtain(key).store(
            texel(random), {unit(random), unit(random), unit(random), unit(random)});
        stack.markDirty(key);
    }
}

TEST_CASE("Channel stack: the incremental composite equals a full recomposite bit for bit",
          "[paint][layers]") {
    WorkerPool pool(4);
    const TextureFormat formats[] = {defaultFormat(PaintChannel::Diffuse), test::floatRgba(),
                                     defaultFormat(PaintChannel::Normal)};
    for (const TextureFormat& format : formats) {
        ChannelStack stack(PaintChannel::Diffuse, 512, format);
        const uint32_t base = stack.addLayer("base");
        const uint32_t multiply = stack.addLayer("multiply");
        const uint32_t screen = stack.addLayer("screen");
        stack.setBlendMode(multiply, BlendMode::Multiply);
        stack.setBlendMode(screen, BlendMode::Screen);
        std::mt19937 random(3);
        for (int step = 0; step < 24; ++step) {
            switch (random() % 8) {
            case 0: stack.setOpacity(multiply, static_cast<float>(random() % 100) / 100.0f); break;
            case 1: stack.setVisible(screen, random() % 2 == 0); break;
            case 2: stack.setBlendMode(base, allBlendModes()[random() % allBlendModes().size()]); break;
            case 3: stack.moveLayer(screen, random() % stack.layers().size()); break;
            default: scribble(stack, std::array{base, multiply, screen}[random() % 3], random, 50); break;
            }
            stack.updateComposite(step % 2 == 0 ? &pool : nullptr);
            INFO("step " << step);
            REQUIRE(compositeIsFull(stack));
        }
        // Every property change on its own, each checked.
        scribble(stack, base, random, 200);
        scribble(stack, multiply, random, 200);
        scribble(stack, screen, random, 200);
        stack.setVisible(screen, true);
        stack.updateComposite(&pool);
        REQUIRE(compositeIsFull(stack));
        stack.setOpacity(multiply, 0.37f);
        stack.updateComposite(&pool);
        REQUIRE(compositeIsFull(stack));
        stack.setBlendMode(screen, BlendMode::Difference);
        stack.updateComposite(&pool);
        REQUIRE(compositeIsFull(stack));
        stack.setVisible(base, false);
        stack.updateComposite(&pool);
        REQUIRE(compositeIsFull(stack));
        stack.setVisible(base, true);
        stack.moveLayer(base, 2);
        stack.updateComposite(&pool);
        REQUIRE(compositeIsFull(stack));
        stack.removeLayer(multiply);
        stack.updateComposite(&pool);
        REQUIRE(compositeIsFull(stack));
        stack.setVisible(base, false);
        stack.setVisible(screen, false);
        stack.updateComposite(&pool);
        CHECK(stack.composite().keys().empty()); // nothing visible: no composite tiles
    }
}

TEST_CASE("Channel stack: the composite of one opaque Normal layer is the layer", "[paint][layers]") {
    ChannelStack stack(PaintChannel::Diffuse, 512);
    const uint32_t id = stack.addLayer("only");
    Tile& tile = stack.layer(id)->texels.obtain({1001, 9});
    for (int texel = 0; texel < kTileTexels; ++texel) {
        tile.store(texel, {static_cast<float>(texel % 64) / 63.0f, 0.5f, 0.25f, 1.0f});
    }
    stack.markDirty({1001, 9});
    const std::vector<TileKey> updated = stack.updateComposite();
    REQUIRE(updated == std::vector<TileKey>{{1001, 9}});
    CHECK(*stack.composite().find({1001, 9}) == tile);
    CHECK_FALSE(stack.hasDirtyTiles());
}

TEST_CASE("Paint document: one stack per channel at one size and format", "[paint][layers]") {
    PaintDocument document;
    ChannelStack* diffuse = document.addChannel(PaintChannel::Diffuse, 4096);
    REQUIRE(diffuse != nullptr);
    CHECK(document.addChannel(PaintChannel::Diffuse, 4096) == diffuse);
    CHECK(document.addChannel(PaintChannel::Diffuse, 8192) == nullptr);
    CHECK(document.addChannel(PaintChannel::Bump, 1000) == nullptr);
    CHECK(document.channel(PaintChannel::Gloss) == nullptr);
    CHECK(document.removeChannel(PaintChannel::Diffuse));
    CHECK(document.channels().empty());
}

} // namespace
} // namespace cumadh::paint
