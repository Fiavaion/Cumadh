// PaintChannelTextures in GPU mode (paint_textures.h; ARCHITECTURE ADR-023): composites on the
// GPU, read back into the stack, and every display write through the GPU paint engine.
// Split from paint_textures.cpp.

#include "app/paint_textures.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace cumadh::app {
namespace {

// Whether any visible layer of `stack` holds tile `key` (ChannelStack::updateComposite's test:
// a key no visible layer holds has no composite tile).
bool heldByVisibleLayer(const paint::ChannelStack& stack, paint::TileKey key) {
    return std::any_of(stack.layers().begin(), stack.layers().end(), [&](const paint::PaintLayer& layer) {
        return layer.visible && layer.texels.find(key) != nullptr;
    });
}

void copyBytes(const std::vector<std::byte>& bytes, std::size_t index, std::size_t tileBytes,
               paint::Tile& tile) {
    const std::byte* source = bytes.data() + index * tileBytes;
    if (auto* u8 = tile.uint8Samples()) {
        std::memcpy(u8->data(), source, tileBytes);
    } else if (auto* u16 = tile.uint16Samples()) {
        std::memcpy(u16->data(), source, tileBytes);
    } else if (auto* f32 = tile.floatSamples()) {
        std::memcpy(f32->data(), source, tileBytes);
    }
}

} // namespace

void PaintChannelTextures::setGpu(VulkanViewport::PaintJobSink sink, const render::PaintEngineInfo& budget) {
    m_jobSink = budget.ledger ? std::move(sink) : nullptr;
    if (!m_jobSink) {
        m_cache.reset();
        for (auto& [udim, entry] : m_udims) { // CPU patches again: a pyramid from scratch
            entry.pyramid =
                std::make_unique<render::BlockPyramid>(entry.texture->side, entry.texture->format);
        }
        return;
    }
    // The engine's ledger is the one budget (paint/gpu_budget.h): a new engine (a render thread
    // that started again) has a new one, and the cache starts over in it.
    if (!m_cache || m_cache->budget() != budget.ledger) {
        m_cache = std::make_shared<paint::GpuTileCache>(m_format, budget.ledger);
    } else {
        m_cache->invalidate();
    }
}

std::shared_ptr<render::PaintJob> PaintChannelTextures::job(paint::GpuWork work) const {
    auto made = std::make_shared<render::PaintJob>();
    made->work = std::move(work);
    made->decodeSrgb = m_colour;
    for (const auto& [udim, entry] : m_udims) {
        made->textures[udim] = entry.texture;
    }
    return made;
}

void PaintChannelTextures::post(std::shared_ptr<render::PaintJob> job, uint64_t sourceNs) const {
    if (m_jobSink) {
        m_jobSink(std::move(job), sourceNs);
    }
}

std::size_t PaintChannelTextures::flushGpu(paint::ChannelStack& stack, WorkerPool* pool, uint64_t sourceNs) {
    const std::vector<paint::TileKey> keys = stack.takeDirty();
    const std::size_t tileBytes = paint::tileByteSize(m_format);
    std::size_t visible = 1;
    for (const paint::PaintLayer& layer : stack.layers()) {
        visible += layer.visible ? 1 : 0;
    }
    // Keys per job: every layer's tile and the composite of each fit twice over.
    const std::size_t chunk = (std::max<std::size_t>)(1, m_cache->plannableSlots() / (visible * 2));
    paint::Tile tile(m_format);
    std::vector<paint::TileKey> failed;
    for (std::size_t first = 0; first < keys.size(); first += chunk) {
        const std::span<const paint::TileKey> run =
            std::span<const paint::TileKey>(keys).subspan(first, (std::min)(chunk, keys.size() - first));
        m_cache->invalidate(); // the CPU changed tiles behind the cache's back
        paint::GpuWork work;
        m_cache->beginWork(work);
        std::vector<paint::TileKey> readKeys;
        bool fits = true;
        const int perSide = stack.side() / paint::kTileSide;
        for (const paint::TileKey& key : run) {
            uint32_t displaySlot = paint::kGpuNone;
            if (heldByVisibleLayer(stack, key)) {
                paint::GpuCompositeTile composite;
                composite.outSlot = m_cache->compositeSlot(key, work);
                composite.firstLayer = static_cast<uint32_t>(work.compositeLayers.size());
                fits = fits && composite.outSlot != paint::kGpuNone;
                for (const paint::PaintLayer& layer : stack.layers()) {
                    const paint::Tile* held = layer.visible ? layer.texels.find(key) : nullptr;
                    if (held == nullptr || !fits) {
                        continue;
                    }
                    const uint32_t slot = m_cache->layerSlot(layer.id, key, held, work);
                    fits = fits && slot != paint::kGpuNone;
                    work.compositeLayers.push_back({slot, layer.blend, layer.opacity});
                }
                composite.layerCount =
                    static_cast<uint32_t>(work.compositeLayers.size()) - composite.firstLayer;
                work.composites.push_back(composite);
                work.readbackSlots.push_back(composite.outSlot);
                readKeys.push_back(key);
                displaySlot = composite.outSlot;
            } else {
                stack.putComposite(key, nullptr);
            }
            work.displays.push_back({key.udim, static_cast<int>(key.index) % perSide,
                                     static_cast<int>(key.index) / perSide, displaySlot});
        }
        m_cache->endWork(work);
        work.sourceNs = sourceNs;
        std::shared_ptr<paint::GpuReadback> readback;
        if (fits && !readKeys.empty()) {
            readback = std::make_shared<paint::GpuReadback>();
            work.readback = readback;
        }
        if (!fits) {
            failed.insert(failed.end(), run.begin(), run.end());
            continue;
        }
        post(job(std::move(work)), sourceNs);
        if (!readback) {
            continue;
        }
        if (readback->wait(kReadbackWait) != paint::GpuReadback::State::Done) {
            spdlog::warn("A paint composite was not read back from the GPU ({}); the CPU composites it",
                         readback->error());
            failed.insert(failed.end(), readKeys.begin(), readKeys.end());
            continue;
        }
        for (std::size_t i = 0; i < readKeys.size(); ++i) {
            copyBytes(readback->bytes(), i, tileBytes, tile);
            stack.putComposite(readKeys[i], &tile);
        }
    }
    if (!failed.empty()) {
        // The CPU's composite for what the GPU could not do; shown when a renderer can.
        m_cache->invalidate();
        for (const paint::TileKey& key : failed) {
            stack.markDirty(key);
        }
        const std::vector<paint::TileKey> done = stack.updateComposite(pool);
        showGpu(stack, done, sourceNs);
    }
    return keys.size();
}

void PaintChannelTextures::showGpu(const paint::ChannelStack& stack, std::span<const paint::TileKey> keys,
                                   uint64_t sourceNs) {
    const std::size_t chunk = (std::max<std::size_t>)(1, m_cache->plannableSlots() / 2);
    const int perSide = stack.side() / paint::kTileSide;
    for (std::size_t first = 0; first < keys.size(); first += chunk) {
        const std::span<const paint::TileKey> run =
            keys.subspan(first, (std::min)(chunk, keys.size() - first));
        m_cache->invalidate();
        paint::GpuWork work;
        m_cache->beginWork(work);
        for (const paint::TileKey& key : run) {
            const paint::Tile* composite = stack.composite().find(key);
            const uint32_t slot =
                composite != nullptr ? m_cache->layerSlot(0, key, composite, work) : paint::kGpuNone;
            work.displays.push_back({key.udim, static_cast<int>(key.index) % perSide,
                                     static_cast<int>(key.index) / perSide, slot});
        }
        m_cache->endWork(work);
        work.sourceNs = sourceNs;
        post(job(std::move(work)), sourceNs);
    }
}

} // namespace cumadh::app
