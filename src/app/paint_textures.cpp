#include "app/paint_textures.h"

#include "core/image/image.h"
#include "core/math/worker_pool.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <string>
#include <utility>

namespace cumadh::app {
Image compositeBlock(const paint::ChannelStack& stack, paint::TileKey key) {
    const paint::TextureFormat& format = stack.format();
    std::string error;
    std::optional<Image> image = Image::create(paint::kTileSide, paint::kTileSide, format.channels,
                                               format.type, error, format.colorSpace);
    const paint::Tile* tile = stack.composite().find(key);
    if (image && tile != nullptr) {
        if (const auto* bytes = tile->uint8Samples()) {
            *image->uint8Samples() = *bytes;
        } else if (const auto* words = tile->uint16Samples()) {
            *image->uint16Samples() = *words;
        } else if (const auto* floats = tile->floatSamples()) {
            *image->floatSamples() = *floats;
        }
    }
    return std::move(*image); // 64 x 64 of a valid format always fits
}

std::optional<MaterialChannel> materialChannelOf(paint::PaintChannel channel) {
    switch (channel) {
    case paint::PaintChannel::Diffuse: return MaterialChannel::Diffuse;
    case paint::PaintChannel::Specular: return MaterialChannel::Specular;
    case paint::PaintChannel::Gloss: return MaterialChannel::Gloss;
    case paint::PaintChannel::Bump: return MaterialChannel::Bump;
    case paint::PaintChannel::Normal: return MaterialChannel::Normal;
    case paint::PaintChannel::Reflection: return MaterialChannel::Reflection;
    case paint::PaintChannel::Emissive: return MaterialChannel::Emissive;
    case paint::PaintChannel::Opacity:
    case paint::PaintChannel::Incandescence: return std::nullopt;
    }
    return std::nullopt;
}

PaintChannelTextures::PaintChannelTextures(const paint::ChannelStack& stack, std::span<const int> udims,
                                           MaterialChannel channel)
    : m_channel(channel), m_colour(isColourChannel(channel)), m_format(stack.format()) {
    const paint::TextureFormat& format = stack.format();
    const render::TexelFormat texel = render::texelFormatFor(format.type, format.colorSpace, m_colour);
    for (const int udim : udims) {
        auto texture = std::make_shared<render::LiveTexture>();
        texture->side = stack.side();
        texture->format = texel;
        m_udims[udim] = Udim{std::move(texture), std::make_unique<render::BlockPyramid>(stack.side(), texel)};
    }
}

std::vector<render::MaterialTextureTile> PaintChannelTextures::tiles() const {
    std::vector<render::MaterialTextureTile> tiles;
    for (const auto& [udim, entry] : m_udims) {
        tiles.push_back({udim, nullptr, entry.texture});
    }
    return tiles;
}

std::shared_ptr<const render::LiveTexture> PaintChannelTextures::texture(int udim) const {
    const auto it = m_udims.find(udim);
    return it != m_udims.end() ? it->second.texture : nullptr;
}

std::size_t PaintChannelTextures::flush(paint::ChannelStack& stack, WorkerPool* pool,
                                        const VulkanViewport::TexturePatchSink& sink, uint64_t sourceNs) {
    if (!stack.hasDirtyTiles()) {
        return 0;
    }
    if (gpu()) {
        return flushGpu(stack, pool, sourceNs);
    }
    const std::vector<paint::TileKey> keys = stack.updateComposite(pool);
    send(stack, keys, pool, sink, sourceNs);
    return keys.size();
}

void PaintChannelTextures::resend(const paint::ChannelStack& stack, WorkerPool* pool,
                                  const VulkanViewport::TexturePatchSink& sink) {
    const std::vector<paint::TileKey> keys = stack.composite().keys();
    if (gpu()) {
        m_cache->invalidate(); // the engine that held its pools is gone
        showGpu(stack, keys, 0);
        return;
    }
    send(stack, keys, pool, sink, 0);
}

void PaintChannelTextures::send(const paint::ChannelStack& stack, std::span<const paint::TileKey> keys,
                                WorkerPool* pool, const VulkanViewport::TexturePatchSink& sink,
                                uint64_t sourceNs) {
    // Keys ascend by UDIM, so each UDIM tile's keys are one run.
    const int perSide = stack.side() / paint::kTileSide;
    for (std::size_t first = 0; first < keys.size();) {
        std::size_t end = first;
        while (end < keys.size() && keys[end].udim == keys[first].udim) {
            ++end;
        }
        const auto it = m_udims.find(keys[first].udim);
        if (it == m_udims.end()) {
            first = end; // painted outside the UV layout's tiles: not shown
            continue;
        }
        Udim& udim = it->second;
        const std::span<const paint::TileKey> run = keys.subspan(first, end - first);
        // The blocks' own levels on the pool (each block its own output), then the levels
        // above them here, in key order.
        std::vector<std::vector<render::TextureRegion>> regions(run.size());
        std::vector<std::array<float, 4>> tops(run.size());
        const auto convert = [&](std::size_t begin, std::size_t stop) {
            for (std::size_t i = begin; i < stop; ++i) {
                const int x = static_cast<int>(run[i].index) % perSide;
                const int y = static_cast<int>(run[i].index) / perSide;
                render::blockLevels(compositeBlock(stack, run[i]), x, y, m_colour, regions[i], tops[i]);
            }
        };
        if (pool != nullptr) {
            pool->parallelFor(run.size(), 4, convert);
        } else {
            convert(0, run.size());
        }
        auto patch = std::make_shared<render::TexturePatch>();
        patch->texture = udim.texture;
        for (std::size_t i = 0; i < run.size(); ++i) {
            udim.pyramid->setTop(static_cast<int>(run[i].index) % perSide,
                                 static_cast<int>(run[i].index) / perSide, tops[i]);
            for (render::TextureRegion& region : regions[i]) {
                patch->regions.push_back(std::move(region));
            }
        }
        udim.pyramid->takeRegions(patch->regions);
        if (sink) {
            sink(std::move(patch), sourceNs);
        }
        first = end;
    }
}

} // namespace cumadh::app
