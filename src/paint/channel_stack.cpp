#include "paint/channel_stack.h"

#include "core/math/worker_pool.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace cumadh::paint {

ChannelStack::ChannelStack(PaintChannel channel, int side, const TextureFormat& format)
    : m_channel(channel), m_side(side), m_format(format), m_composite(format, side) {}

const PaintLayer* ChannelStack::layer(uint32_t id) const {
    for (const PaintLayer& l : m_layers) {
        if (l.id == id) {
            return &l;
        }
    }
    return nullptr;
}

PaintLayer* ChannelStack::layer(uint32_t id) {
    for (PaintLayer& l : m_layers) {
        if (l.id == id) {
            return &l;
        }
    }
    return nullptr;
}

std::optional<std::size_t> ChannelStack::indexOf(uint32_t id) const {
    for (std::size_t i = 0; i < m_layers.size(); ++i) {
        if (m_layers[i].id == id) {
            return i;
        }
    }
    return std::nullopt;
}

uint32_t ChannelStack::addLayer(std::string name) {
    const uint32_t id = m_nextId++;
    m_layers.push_back(PaintLayer{id, std::move(name), 1.0f, true, false, BlendMode::Normal,
                                  TiledTexture(m_format, m_side)});
    return id; // empty: the composite does not change
}

bool ChannelStack::insertLayer(PaintLayer layer, std::size_t index) {
    if (index > m_layers.size() || this->layer(layer.id) != nullptr || layer.texels.format() != m_format ||
        layer.texels.side() != m_side) {
        return false;
    }
    m_nextId = std::max(m_nextId, layer.id + 1);
    markLayerDirty(layer);
    m_layers.insert(m_layers.begin() + static_cast<std::ptrdiff_t>(index), std::move(layer));
    return true;
}

bool ChannelStack::removeLayer(uint32_t id) { return takeLayer(id).has_value(); }

std::optional<PaintLayer> ChannelStack::takeLayer(uint32_t id) {
    const std::optional<std::size_t> index = indexOf(id);
    if (!index) {
        return std::nullopt;
    }
    markLayerDirty(m_layers[*index]);
    PaintLayer taken = std::move(m_layers[*index]);
    m_layers.erase(m_layers.begin() + static_cast<std::ptrdiff_t>(*index));
    return taken;
}

bool ChannelStack::moveLayer(uint32_t id, std::size_t index) {
    const std::optional<std::size_t> from = indexOf(id);
    if (!from || index >= m_layers.size()) {
        return false;
    }
    PaintLayer moved = std::move(m_layers[*from]);
    m_layers.erase(m_layers.begin() + static_cast<std::ptrdiff_t>(*from));
    m_layers.insert(m_layers.begin() + static_cast<std::ptrdiff_t>(index), std::move(moved));
    markLayerDirty(m_layers[index]);
    return true;
}

bool ChannelStack::setOpacity(uint32_t id, float opacity) {
    PaintLayer* l = layer(id);
    if (l == nullptr) {
        return false;
    }
    l->opacity = std::clamp(opacity, 0.0f, 1.0f);
    markLayerDirty(*l);
    return true;
}

bool ChannelStack::setVisible(uint32_t id, bool visible) {
    PaintLayer* l = layer(id);
    if (l == nullptr) {
        return false;
    }
    l->visible = visible;
    markLayerDirty(*l);
    return true;
}

bool ChannelStack::setLocked(uint32_t id, bool locked) {
    PaintLayer* l = layer(id);
    if (l == nullptr) {
        return false;
    }
    l->locked = locked; // no change to the composite
    return true;
}

bool ChannelStack::setBlendMode(uint32_t id, BlendMode mode) {
    PaintLayer* l = layer(id);
    if (l == nullptr) {
        return false;
    }
    l->blend = mode;
    markLayerDirty(*l);
    return true;
}

bool ChannelStack::rename(uint32_t id, std::string name) {
    PaintLayer* l = layer(id);
    if (l == nullptr) {
        return false;
    }
    l->name = std::move(name);
    return true;
}

bool ChannelStack::acceptsPaint(uint32_t id) const {
    const PaintLayer* l = layer(id);
    return l != nullptr && l->visible && !l->locked;
}

void ChannelStack::setNextLayerId(uint32_t id) {
    uint32_t next = id;
    for (const PaintLayer& l : m_layers) {
        next = std::max(next, l.id + 1);
    }
    m_nextId = next;
}

void ChannelStack::markLayerDirty(const PaintLayer& layer) {
    for (const TileKey& key : layer.texels.keys()) {
        m_dirty.insert(key);
    }
}

bool compositeTile(const ChannelStack& stack, TileKey key, Tile& out) {
    struct Source {
        const Tile* tile;
        BlendMode blend;
        float opacity;
    };
    std::vector<Source> sources;
    for (const PaintLayer& layer : stack.layers()) {
        if (!layer.visible) {
            continue;
        }
        if (const Tile* tile = layer.texels.find(key)) {
            sources.push_back({tile, layer.blend, layer.opacity});
        }
    }
    if (sources.empty()) {
        return false;
    }
    for (int texel = 0; texel < kTileTexels; ++texel) {
        Rgba backdrop; // transparent
        for (const Source& source : sources) {
            backdrop = compositeLayer(source.blend, backdrop, source.tile->load(texel), source.opacity);
        }
        out.store(texel, backdrop);
    }
    return true;
}

std::vector<TileKey> ChannelStack::updateComposite(WorkerPool* pool) {
    std::vector<TileKey> keys(m_dirty.begin(), m_dirty.end());
    m_dirty.clear();
    // Allocation and release on this thread; the texels on the pool.
    std::vector<TileKey> held;
    std::vector<Tile*> targets;
    for (const TileKey& key : keys) {
        bool anyVisible = false;
        for (const PaintLayer& l : m_layers) {
            if (l.visible && l.texels.find(key) != nullptr) {
                anyVisible = true;
                break;
            }
        }
        if (anyVisible) {
            held.push_back(key);
            targets.push_back(&m_composite.obtain(key));
        } else {
            m_composite.put(key, nullptr);
        }
    }
    const auto chunk = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            compositeTile(*this, held[i], *targets[i]);
        }
    };
    if (pool != nullptr) {
        pool->parallelFor(held.size(), 2, chunk);
    } else {
        chunk(0, held.size());
    }
    return keys;
}

void ChannelStack::recompositeAll(WorkerPool* pool) {
    markAllDirty();
    updateComposite(pool);
}

void ChannelStack::markAllDirty() {
    for (const PaintLayer& l : m_layers) {
        markLayerDirty(l);
    }
    for (const TileKey& key : m_composite.keys()) {
        m_dirty.insert(key);
    }
}

std::vector<TileKey> ChannelStack::takeDirty() {
    std::vector<TileKey> keys(m_dirty.begin(), m_dirty.end());
    m_dirty.clear();
    return keys;
}

std::size_t ChannelStack::byteSize() const {
    std::size_t bytes = sizeof(ChannelStack) + m_composite.byteSize();
    for (const PaintLayer& l : m_layers) {
        bytes += sizeof(PaintLayer) + l.name.capacity() + l.texels.byteSize();
    }
    return bytes;
}

ChannelStack* PaintDocument::addChannel(PaintChannel channel, int side, const TextureFormat& format) {
    if (auto it = m_channels.find(channel); it != m_channels.end()) {
        return it->second.side() == side && it->second.format() == format ? &it->second : nullptr;
    }
    std::string error;
    if (!validFormat(format, error) || !TiledTexture::validSide(side)) {
        return nullptr;
    }
    return &m_channels.emplace(channel, ChannelStack(channel, side, format)).first->second;
}

ChannelStack* PaintDocument::channel(PaintChannel channel) {
    const auto it = m_channels.find(channel);
    return it == m_channels.end() ? nullptr : &it->second;
}

const ChannelStack* PaintDocument::channel(PaintChannel channel) const {
    const auto it = m_channels.find(channel);
    return it == m_channels.end() ? nullptr : &it->second;
}

bool PaintDocument::removeChannel(PaintChannel channel) { return m_channels.erase(channel) > 0; }

} // namespace cumadh::paint
