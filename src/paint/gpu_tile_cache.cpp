#include "paint/gpu_tile_cache.h"

#include <algorithm>
#include <atomic>
#include <cstring>

namespace cre::paint {
namespace {

std::atomic<uint64_t> g_nextSerial{1};

} // namespace

GpuTileCache::GpuTileCache(const TextureFormat& format, uint32_t maxSlots)
    : m_format(format), m_tileBytes(tileByteSize(format)), m_channel(std::make_shared<GpuChannel>()),
      m_maxSlots(maxSlots) {
    m_channel->format = format;
    m_channel->serial = g_nextSerial.fetch_add(1);
}

void GpuTileCache::invalidate() {
    m_entries.clear();
    m_scratch.clear();
    m_free.clear();
    for (uint32_t slot = m_capacity; slot-- > 0;) {
        m_free.push_back(slot); // handed out lowest first
    }
    m_fresh = true;
    m_masksUsed = 0;
}

void GpuTileCache::beginWork(GpuWork& work) {
    ++m_work;
    work.channel = m_channel;
    work.fresh = m_fresh;
}

void GpuTileCache::endWork(GpuWork& work) {
    work.poolSlots = m_capacity;
    work.maskSlots = m_maskCapacity;
    if (!work.empty()) {
        m_fresh = false; // an empty work is never posted, so the next one must still say fresh
    }
}

GpuTileCache::Entry* GpuTileCache::touch(const Id& id) {
    const auto it = m_entries.find(id);
    if (it == m_entries.end()) {
        return nullptr;
    }
    it->second.lastUse = m_work;
    return &it->second;
}

bool GpuTileCache::evict() {
    // A quarter of the resident entries that may go, oldest first (whole sweeps, so an
    // eviction is not a scan per slot).
    std::vector<std::pair<uint64_t, Id>> candidates;
    for (const auto& [id, entry] : m_entries) {
        if (!entry.pinned && entry.lastUse != m_work) {
            candidates.emplace_back(entry.lastUse, id);
        }
    }
    if (candidates.empty()) {
        return false;
    }
    std::sort(candidates.begin(), candidates.end());
    const std::size_t count = std::max<std::size_t>(1, m_entries.size() / 4);
    for (std::size_t i = 0; i < std::min(count, candidates.size()); ++i) {
        const auto it = m_entries.find(candidates[i].second);
        m_free.push_back(it->second.slot);
        m_entries.erase(it);
    }
    return true;
}

uint32_t GpuTileCache::take() {
    if (m_free.empty() && m_capacity < m_maxSlots) {
        const uint32_t grown = std::min(m_maxSlots, std::max(kInitialSlots, m_capacity * 2));
        for (uint32_t slot = grown; slot-- > m_capacity;) {
            m_free.push_back(slot);
        }
        m_capacity = grown;
    }
    if (m_free.empty() && !evict()) {
        return kGpuNone;
    }
    const uint32_t slot = m_free.back();
    m_free.pop_back();
    return slot;
}

uint32_t GpuTileCache::layerSlot(uint32_t layer, TileKey key, const Tile* cpuTile, GpuWork& work) {
    const Id id{layer, key};
    if (const Entry* entry = touch(id)) {
        return entry->slot;
    }
    const uint32_t slot = take();
    if (slot == kGpuNone) {
        return kGpuNone;
    }
    m_entries[id] = Entry{slot, m_work, false};
    if (cpuTile == nullptr || cpuTile->isZero()) {
        work.zeroSlots.push_back(slot);
        return slot;
    }
    work.uploadSlots.push_back(slot);
    const std::size_t at = work.uploadBytes.size();
    work.uploadBytes.resize(at + m_tileBytes);
    const void* source = nullptr;
    if (const auto* bytes = cpuTile->uint8Samples()) {
        source = bytes->data();
    } else if (const auto* words = cpuTile->uint16Samples()) {
        source = words->data();
    } else if (const auto* floats = cpuTile->floatSamples()) {
        source = floats->data();
    }
    std::memcpy(work.uploadBytes.data() + at, source, m_tileBytes);
    return slot;
}

uint32_t GpuTileCache::compositeSlot(TileKey key, GpuWork& /*work*/) {
    const Id id{0, key};
    if (const Entry* entry = touch(id)) {
        return entry->slot;
    }
    const uint32_t slot = take();
    if (slot != kGpuNone) {
        m_entries[id] = Entry{slot, m_work, false};
    }
    return slot;
}

uint32_t GpuTileCache::scratchSlot(GpuWork& /*work*/) {
    const uint32_t slot = take();
    if (slot != kGpuNone) {
        m_scratch.push_back(slot);
    }
    return slot;
}

void GpuTileCache::releaseScratch(uint32_t slot) {
    const auto it = std::find(m_scratch.begin(), m_scratch.end(), slot);
    if (it != m_scratch.end()) {
        m_scratch.erase(it);
        m_free.push_back(slot);
    }
}

void GpuTileCache::pin(uint32_t layer, TileKey key, bool pinned) {
    const auto it = m_entries.find(Id{layer, key});
    if (it != m_entries.end()) {
        it->second.pinned = pinned;
    }
}

void GpuTileCache::unpinAll() {
    for (auto& [id, entry] : m_entries) {
        entry.pinned = false;
    }
}

uint32_t GpuTileCache::maskSlot(GpuWork& work) {
    if (m_masksUsed == m_maskCapacity) {
        if (m_maskCapacity >= m_maxSlots) {
            return kGpuNone;
        }
        m_maskCapacity = std::min(m_maxSlots, std::max(kInitialSlots, m_maskCapacity * 2));
    }
    const uint32_t slot = m_masksUsed++;
    work.zeroMasks.push_back(slot);
    return slot;
}

} // namespace cre::paint
