#include "paint/paint_persistence.h"

#include "core/json/format_name.h"
#include "sculpt/json_number.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>

namespace cumadh::paint {
namespace {

constexpr const char* kFormatName = "cumadh-paint-channel";
constexpr int kVersion = 1;

const char* pixelId(PixelType type) {
    switch (type) {
    case PixelType::UInt8: return "uint8";
    case PixelType::UInt16: return "uint16";
    case PixelType::Float32: return "float32";
    }
    return "uint8";
}

std::optional<PixelType> pixelFromId(const std::string& id) {
    if (id == "uint8") {
        return PixelType::UInt8;
    }
    if (id == "uint16") {
        return PixelType::UInt16;
    }
    if (id == "float32") {
        return PixelType::Float32;
    }
    return std::nullopt;
}

// Row by row between a tile and the 64 x 64 rectangle of `image` at tile (tx, ty).
template <typename T>
void copyToImage(const std::vector<T>& tileSamples, std::vector<T>& imageSamples, const Image& image, int tx,
                 int ty) {
    const auto rowSamples = static_cast<std::size_t>(kTileSide * image.channels());
    for (int row = 0; row < kTileSide; ++row) {
        std::memcpy(imageSamples.data() + image.index(tx * kTileSide, ty * kTileSide + row, 0),
                    tileSamples.data() + static_cast<std::size_t>(row) * rowSamples, rowSamples * sizeof(T));
    }
}

template <typename T>
void copyFromImage(const std::vector<T>& imageSamples, std::vector<T>& tileSamples, const Image& image,
                   int tx, int ty) {
    const auto rowSamples = static_cast<std::size_t>(kTileSide * image.channels());
    for (int row = 0; row < kTileSide; ++row) {
        std::memcpy(tileSamples.data() + static_cast<std::size_t>(row) * rowSamples,
                    imageSamples.data() + image.index(tx * kTileSide, ty * kTileSide + row, 0),
                    rowSamples * sizeof(T));
    }
}

void copyToImage(const Tile& tile, Image& image, int tx, int ty) {
    switch (tile.format().type) {
    case PixelType::UInt8: copyToImage(*tile.uint8Samples(), *image.uint8Samples(), image, tx, ty); break;
    case PixelType::UInt16: copyToImage(*tile.uint16Samples(), *image.uint16Samples(), image, tx, ty); break;
    case PixelType::Float32: copyToImage(*tile.floatSamples(), *image.floatSamples(), image, tx, ty); break;
    }
}

void copyFromImage(const Image& image, Tile& tile, int tx, int ty) {
    switch (tile.format().type) {
    case PixelType::UInt8: copyFromImage(*image.uint8Samples(), *tile.uint8Samples(), image, tx, ty); break;
    case PixelType::UInt16:
        copyFromImage(*image.uint16Samples(), *tile.uint16Samples(), image, tx, ty);
        break;
    case PixelType::Float32: copyFromImage(*image.floatSamples(), *tile.floatSamples(), image, tx, ty); break;
    }
}

const json::Value* member(const json::Value& object, const char* key, json::Value::Type type,
                          std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr || value->type() != type) {
        error = std::string("\"") + key + "\" is missing or of the wrong type";
        return nullptr;
    }
    return value;
}

bool readInteger(const json::Value& object, const char* key, double low, double high, double& out,
                 std::string& error) {
    const json::Value* value = member(object, key, json::Value::Type::Number, error);
    if (value == nullptr) {
        return false;
    }
    out = value->asNumber();
    if (!(out >= low && out <= high) || std::floor(out) != out) {
        error = std::string("\"") + key + "\" is out of range";
        return false;
    }
    return true;
}

} // namespace

std::optional<std::vector<UdimImage>> layerToImages(const ChannelStack& stack, const PaintLayer& layer,
                                                    std::string& error) {
    std::vector<UdimImage> out;
    const TextureFormat& format = stack.format();
    const int tilesPerSide = layer.texels.tilesPerSide();
    for (const int udim : layer.texels.udims()) {
        std::optional<Image> image =
            Image::create(stack.side(), stack.side(), format.channels, format.type, error, format.colorSpace);
        if (!image) {
            return std::nullopt;
        }
        for (const TileKey& key : layer.texels.keys()) {
            if (key.udim != udim) {
                continue;
            }
            copyToImage(*layer.texels.find(key), *image, static_cast<int>(key.index) % tilesPerSide,
                        static_cast<int>(key.index) / tilesPerSide);
        }
        out.push_back({udim, std::move(*image)});
    }
    return out;
}

bool layerFromImages(TiledTexture& texels, std::span<const UdimImage> images, std::string& error) {
    const TextureFormat& format = texels.format();
    std::set<int> seen;
    for (const UdimImage& u : images) {
        if (!validUdim(u.udim) || !seen.insert(u.udim).second) {
            error = "UDIM tile " + std::to_string(u.udim) + " is not a valid, unique tile number";
            return false;
        }
        if (u.image.width() != texels.side() || u.image.height() != texels.side() ||
            u.image.channels() != format.channels || u.image.type() != format.type) {
            error = "the image of UDIM tile " + std::to_string(u.udim) + " is not " +
                    std::to_string(texels.side()) + " x " + std::to_string(texels.side()) + " with " +
                    std::to_string(format.channels) + " " + pixelTypeName(format.type) + " channels";
            return false;
        }
    }
    TiledTexture loaded(format, texels.side());
    const int tilesPerSide = texels.tilesPerSide();
    Tile tile(format); // every sample is overwritten for each tile
    for (const UdimImage& u : images) {
        for (int ty = 0; ty < tilesPerSide; ++ty) {
            for (int tx = 0; tx < tilesPerSide; ++tx) {
                copyFromImage(u.image, tile, tx, ty);
                if (!tile.isZero()) {
                    loaded.put({u.udim, static_cast<uint32_t>(ty * tilesPerSide + tx)}, &tile);
                }
            }
        }
    }
    texels = std::move(loaded);
    return true;
}

json::Value channelToJson(const ChannelStack& stack) {
    json::Array layers;
    for (const PaintLayer& layer : stack.layers()) {
        json::Array udims;
        for (const int udim : layer.texels.udims()) {
            udims.emplace_back(udim);
        }
        layers.push_back(json::Object{
            {"id", static_cast<double>(layer.id)},
            {"name", layer.name},
            {"opacity", sculpt::shortestDecimal(layer.opacity)},
            {"visible", layer.visible},
            {"locked", layer.locked},
            {"blend", std::string(blendModeId(layer.blend))},
            {"udims", std::move(udims)},
        });
    }
    return json::Object{
        {"format", kFormatName},
        {"version", kVersion},
        {"channel", std::string(paintChannelId(stack.channel()))},
        {"size", stack.side()},
        {"pixel", pixelId(stack.format().type)},
        {"channels", stack.format().channels},
        {"colorSpace", stack.format().colorSpace == ColorSpace::Srgb ? "srgb" : "linear"},
        {"nextLayerId", static_cast<double>(stack.nextLayerId())},
        {"layers", std::move(layers)},
    };
}

std::optional<ChannelStack> channelFromJson(const json::Value& document, std::string& error) {
    using Type = json::Value::Type;
    if (!document.isObject()) {
        error = "the paint channel metadata is not an object";
        return std::nullopt;
    }
    const json::Value* format = member(document, "format", Type::String, error);
    if (format == nullptr || !json::isFormatName(format->asString(), kFormatName)) {
        error = "not a Cumadh paint channel (\"format\")";
        return std::nullopt;
    }
    double version = 0;
    if (!readInteger(document, "version", 1, kVersion, version, error)) {
        return std::nullopt;
    }
    const json::Value* channelId = member(document, "channel", Type::String, error);
    const json::Value* pixel = member(document, "pixel", Type::String, error);
    const json::Value* space = member(document, "colorSpace", Type::String, error);
    const json::Value* layers = member(document, "layers", Type::ArrayValue, error);
    double size = 0;
    double channels = 0;
    double nextId = 0;
    if (channelId == nullptr || pixel == nullptr || space == nullptr || layers == nullptr ||
        !readInteger(document, "size", TiledTexture::kMinSide, TiledTexture::kMaxSide, size, error) ||
        !readInteger(document, "channels", 2, 4, channels, error) ||
        !readInteger(document, "nextLayerId", 1, 4294967295.0, nextId, error)) {
        return std::nullopt;
    }
    const std::optional<PaintChannel> channel = paintChannelFromId(channelId->asString());
    const std::optional<PixelType> type = pixelFromId(pixel->asString());
    if (!channel || !type || (space->asString() != "srgb" && space->asString() != "linear")) {
        error = "unknown \"channel\", \"pixel\" or \"colorSpace\"";
        return std::nullopt;
    }
    const TextureFormat textureFormat{*type, static_cast<int>(channels),
                                      space->asString() == "srgb" ? ColorSpace::Srgb : ColorSpace::Linear};
    if (!validFormat(textureFormat, error) || !TiledTexture::validSide(static_cast<int>(size))) {
        if (error.empty()) {
            error = "\"size\" is not a power of two";
        }
        return std::nullopt;
    }
    ChannelStack stack(*channel, static_cast<int>(size), textureFormat);
    for (const json::Value& entry : layers->asArray()) {
        double id = 0;
        double opacity = 0;
        const json::Value* name = member(entry, "name", Type::String, error);
        const json::Value* visible = name != nullptr ? member(entry, "visible", Type::Bool, error) : nullptr;
        const json::Value* locked = visible != nullptr ? member(entry, "locked", Type::Bool, error) : nullptr;
        const json::Value* blend = locked != nullptr ? member(entry, "blend", Type::String, error) : nullptr;
        if (blend == nullptr || !readInteger(entry, "id", 1, 4294967294.0, id, error)) {
            return std::nullopt;
        }
        const json::Value* opacityValue = member(entry, "opacity", Type::Number, error);
        if (opacityValue == nullptr) {
            return std::nullopt;
        }
        opacity = opacityValue->asNumber();
        const std::optional<BlendMode> mode = blendModeFromId(blend->asString());
        if (!(opacity >= 0.0 && opacity <= 1.0) || !mode) {
            error = "a layer's \"opacity\" or \"blend\" is invalid";
            return std::nullopt;
        }
        PaintLayer layer{static_cast<uint32_t>(id),
                         name->asString(),
                         static_cast<float>(opacity),
                         visible->asBool(),
                         locked->asBool(),
                         *mode,
                         TiledTexture(textureFormat, static_cast<int>(size))};
        if (!stack.insertLayer(std::move(layer), stack.layers().size())) {
            error = "two layers have the id " + std::to_string(static_cast<uint32_t>(id));
            return std::nullopt;
        }
    }
    stack.setNextLayerId(static_cast<uint32_t>(nextId));
    return stack;
}

std::vector<int> layerUdims(const json::Value& document, uint32_t id) {
    std::vector<int> out;
    const json::Value* layers = document.find("layers");
    if (layers == nullptr || !layers->isArray()) {
        return out;
    }
    for (const json::Value& entry : layers->asArray()) {
        const json::Value* entryId = entry.find("id");
        const json::Value* udims = entry.find("udims");
        if (entryId == nullptr || !entryId->isNumber() || entryId->asNumber() != static_cast<double>(id) ||
            udims == nullptr || !udims->isArray()) {
            continue;
        }
        for (const json::Value& udim : udims->asArray()) {
            if (udim.isNumber() && validUdim(static_cast<int>(udim.asNumber()))) {
                out.push_back(static_cast<int>(udim.asNumber()));
            }
        }
    }
    return out;
}

std::string paintLayerFile(const ChannelStack& stack, uint32_t layerId, int udim) {
    const char* extension = stack.format().type == PixelType::Float32 ? "exr" : "png";
    return "paint/" + std::string(paintChannelId(stack.channel())) + "/layer" + std::to_string(layerId) +
           "." + std::to_string(udim) + "." + extension;
}

} // namespace cumadh::paint
