// Paint layers to images and back, through files, and the channel metadata: bit for bit
// (PRD M4 "Paint layers survive .cumadh save/load bit-exactly"; paint/paint_persistence.h,
// ADR-019).

#include "paint/paint_persistence.h"
#include "paint_test_support.h"

#include "io/image/image_io.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <limits>
#include <random>

namespace cumadh::paint {
namespace {

// Random samples in a scattering of tiles over two UDIM tiles, with the corners of each
// sample type (0, max, -0.0, a NaN payload, infinities, subnormals).
void fillRandom(TiledTexture& texture, uint32_t seed) {
    std::mt19937 random(seed);
    for (int i = 0; i < 12; ++i) {
        const TileKey key{i % 3 == 0 ? 1002 : 1001, static_cast<uint32_t>(random() % texture.tilesPerUdim())};
        Tile& tile = texture.obtain(key);
        if (auto* u8 = tile.uint8Samples()) {
            for (auto& s : *u8) {
                s = static_cast<uint8_t>(random());
            }
        } else if (auto* u16 = tile.uint16Samples()) {
            for (auto& s : *u16) {
                s = static_cast<uint16_t>(random());
            }
            (*u16)[0] = 65535;
        } else {
            std::vector<float>& f = *tile.floatSamples();
            for (auto& s : f) {
                const uint32_t bits =
                    static_cast<uint32_t>(random()) & 0xbfffffffu; // finite or not, any sign
                std::memcpy(&s, &bits, sizeof s);
            }
            f[0] = -0.0f;
            f[1] = std::numeric_limits<float>::infinity();
            f[2] = std::numeric_limits<float>::denorm_min();
            f[3] = 1e30f;
        }
    }
    // A tile allocated but left zero: no paint, so it may come back unallocated.
    texture.obtain({1001, texture.tilesPerUdim() - 1});
}

TEST_CASE("Paint persistence: layer to images to layer is bit-exact in every sample type",
          "[paint][persist]") {
    const TextureFormat formats[] = {defaultFormat(PaintChannel::Diffuse), defaultFormat(PaintChannel::Gloss),
                                     defaultFormat(PaintChannel::Normal), defaultFormat(PaintChannel::Bump),
                                     defaultFormat(PaintChannel::Emissive)};
    uint32_t seed = 1;
    for (const TextureFormat& format : formats) {
        ChannelStack stack(PaintChannel::Diffuse, 512, format);
        const uint32_t id = stack.addLayer("layer");
        fillRandom(stack.layer(id)->texels, seed++);
        std::string error;
        const std::optional<std::vector<UdimImage>> images = layerToImages(stack, *stack.layer(id), error);
        REQUIRE(images);
        REQUIRE(images->size() == 2);
        CHECK((*images)[0].udim == 1001);
        CHECK((*images)[0].image.colorSpace() == format.colorSpace);
        TiledTexture loaded(format, 512);
        REQUIRE(layerFromImages(loaded, *images, error));
        CHECK(sameContent(loaded, stack.layer(id)->texels));
        CHECK(loaded.keys().size() == stack.layer(id)->texels.keys().size() - 1); // the zero tile
        // The float corner cases kept their bits (sameContent compares bits).
        if (format.type == PixelType::Float32) {
            const TileKey first = stack.layer(id)->texels.keys().front();
            CHECK(*loaded.find(first) == *stack.layer(id)->texels.find(first));
        }
    }
}

TEST_CASE("Paint persistence: through PNG and EXR files bit for bit", "[paint][persist]") {
    for (const PaintChannel channel : {PaintChannel::Diffuse, PaintChannel::Normal, PaintChannel::Bump}) {
        ChannelStack stack(channel, 512);
        const uint32_t id = stack.addLayer("layer");
        fillRandom(stack.layer(id)->texels, 40 + static_cast<uint32_t>(channel));
        std::string error;
        const std::optional<std::vector<UdimImage>> images = layerToImages(stack, *stack.layer(id), error);
        REQUIRE(images);
        std::vector<UdimImage> readBack;
        for (const UdimImage& u : *images) {
            const std::string name = paintLayerFile(stack, id, u.udim);
            const bool exr = name.ends_with(".exr");
            CHECK(exr == (stack.format().type == PixelType::Float32));
            cumadh::test::TempFile file("cumadh_paint_layer", exr ? ".exr" : ".png");
            REQUIRE(io::writeImage(file.path(), u.image) == "");
            io::ImageReadResult read = io::readImage(file.path());
            REQUIRE(read.ok());
            readBack.push_back({u.udim, std::move(read.image)});
        }
        TiledTexture loaded(stack.format(), 512);
        REQUIRE(layerFromImages(loaded, readBack, error));
        CHECK(sameContent(loaded, stack.layer(id)->texels));
    }
}

TEST_CASE("Paint persistence: images of the wrong size type or tile are refused", "[paint][persist]") {
    TiledTexture texels(defaultFormat(PaintChannel::Diffuse), 512);
    texels.obtain({1001, 0}).store(0, {1, 1, 1, 1});
    std::string error;
    std::vector<UdimImage> images;
    images.push_back({1001, *Image::create(256, 256, 4, PixelType::UInt8, error)});
    CHECK_FALSE(layerFromImages(texels, images, error));
    images[0].image = *Image::create(512, 512, 4, PixelType::UInt16, error);
    CHECK_FALSE(layerFromImages(texels, images, error));
    images[0].image = *Image::create(512, 512, 4, PixelType::UInt8, error);
    images[0].udim = 1000;
    CHECK_FALSE(layerFromImages(texels, images, error));
    CHECK(texels.find({1001, 0}) != nullptr); // unchanged by the refusals
    images[0].udim = 1001;
    images.push_back(images[0]);
    CHECK_FALSE(layerFromImages(texels, images, error)); // the same tile twice
}

TEST_CASE("Paint persistence: the channel metadata round-trips through JSON text", "[paint][persist]") {
    ChannelStack stack(PaintChannel::Specular, 2048);
    const uint32_t a = stack.addLayer("Base coat");
    const uint32_t b = stack.addLayer("Grime");
    const uint32_t c = stack.addLayer("Höhe");
    stack.removeLayer(a);
    stack.setOpacity(b, 0.9045f);
    stack.setBlendMode(b, BlendMode::SoftLight);
    stack.setVisible(c, false);
    stack.setLocked(c, true);
    stack.layer(b)->texels.obtain({1003, 5}).store(0, {1, 0, 0, 1});

    const std::string text = json::write(channelToJson(stack));
    std::string error;
    const std::optional<json::Value> parsed = json::parse(text, error);
    REQUIRE(parsed);
    const std::optional<ChannelStack> loaded = channelFromJson(*parsed, error);
    REQUIRE(loaded);
    CHECK(loaded->channel() == PaintChannel::Specular);
    CHECK(loaded->side() == 2048);
    CHECK(loaded->format() == stack.format());
    CHECK(loaded->nextLayerId() == stack.nextLayerId());
    REQUIRE(loaded->layers().size() == 2);
    for (std::size_t i = 0; i < 2; ++i) {
        const PaintLayer& x = stack.layers()[i];
        const PaintLayer& y = loaded->layers()[i];
        CHECK(x.id == y.id);
        CHECK(x.name == y.name);
        CHECK(x.opacity == y.opacity); // the float's bits, through the shortest decimal
        CHECK(x.visible == y.visible);
        CHECK(x.locked == y.locked);
        CHECK(x.blend == y.blend);
    }
    CHECK(layerUdims(*parsed, b) == std::vector<int>{1003});
    CHECK(layerUdims(*parsed, c).empty());
    CHECK(paintLayerFile(stack, b, 1003) == "paint/specular/layer2.1003.png");
}

TEST_CASE("Paint persistence: malformed metadata is refused", "[paint][persist]") {
    ChannelStack stack(PaintChannel::Diffuse, 512);
    stack.addLayer("one");
    const json::Value good = channelToJson(stack);
    std::string error;
    REQUIRE(channelFromJson(good, error));
    const auto without = [&good](const std::string& key, json::Value value) {
        json::Value copy = good;
        for (json::Member& m : copy.asObject()) {
            if (m.first == key) {
                m.second = std::move(value);
            }
        }
        return copy;
    };
    CHECK_FALSE(channelFromJson(without("format", "something-else"), error));
    CHECK_FALSE(channelFromJson(without("version", 2), error));
    CHECK_FALSE(channelFromJson(without("size", 1000), error));
    CHECK_FALSE(channelFromJson(without("pixel", "uint16"), error)); // 16-bit sRGB is not a format
    CHECK_FALSE(channelFromJson(without("channel", "albedo"), error));
    CHECK_FALSE(channelFromJson(json::Value(3), error));
}

} // namespace
} // namespace cumadh::paint
