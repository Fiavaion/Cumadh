#include "paint/gpu_tile_cache.h"

#include <algorithm>
#include <atomic>
#include <cstring>

namespace cumadh::paint {
namespace {

std::atomic<uint64_t> g_nextSerial{1};

std::shared_ptr<GpuChannel> newChannel(const TextureFormat& format) {
    auto channel = std::make_shared<GpuChannel>();
    channel->format = format;
    channel->serial = g_nextSerial.fetch_add(1);
    return channel;
}

uint32_t slotsWithin(uint64_t bytes, std::size_t slotBytes) {
    return static_cast<uint32_t>(std::min<uint64_t>(bytes / slotBytes, 0xFFFFFFF0u));
}

} // namespace

GpuTileCache::GpuTileCache(const TextureFormat& format, std::shared_ptr<GpuMemoryBudget> budget)
    : m_format(format), m_tileBytes(tileByteSize(format)), m_budget(std::move(budget)),
      m_channel(newChannel(format)), m_maxSlots(slotsWithin(m_budget->poolLimit(), m_tileBytes)),
      m_maxMasks(slotsWithin(m_budget->poolLimit(), kMaskTileBytes)) {}

GpuTileCache::~GpuTileCache() {
    m_budget->release(uint64_t{m_capacity} * m_tileBytes + uint64_t{m_maskCapacity} * kMaskTileBytes);
}

void GpuTileCache::reset() {
    m_budget->release(uint64_t{m_capacity} * m_tileBytes + uint64_t{m_maskCapacity} * kMaskTileBytes);
    m_capacity = 0;
    m_maskCapacity = 0;
    m_channel = newChannel(m_format); // the engine lets the old pools go
    invalidate();
}

uint32_t GpuTileCache::grow(uint32_t current, uint32_t most, std::size_t slotBytes, bool tiles) {
    if (current >= most) {
        return current;
    }
    // A doubling, or what the budget has left.
    uint32_t target = std::min(most, std::max(kInitialSlots, current * 2));
    const uint64_t limit = tiles ? m_budget->tileLimit() : m_budget->maskLimit();
    const uint64_t used = m_budget->used();
    const uint64_t room = used < limit ? (limit - used) / slotBytes : 0;
    target = static_cast<uint32_t>(std::min<uint64_t>(target, current + room));
    while (target > current) {
        const uint64_t bytes = uint64_t{target - current} * slotBytes;
        if (tiles ? m_budget->reserveTiles(bytes) : m_budget->reserveMasks(bytes)) {
            return target;
        }
        target = current + (target - current) / 2; // another channel took some meanwhile
    }
    return current;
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
    if (m_free.empty()) {
        const uint32_t grown = grow(m_capacity, m_maxSlots, m_tileBytes, true);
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
        m_maskCapacity = grow(m_maskCapacity, m_maxMasks, kMaskTileBytes, false);
        if (m_masksUsed == m_maskCapacity) {
            return kGpuNone;
        }
    }
    const uint32_t slot = m_masksUsed++;
    work.zeroMasks.push_back(slot);
    return slot;
}

} // namespace cumadh::paint
