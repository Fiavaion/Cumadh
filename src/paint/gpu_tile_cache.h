#pragma once

// Which tiles of a paint channel are in its GPU pool, and where (ARCHITECTURE ADR-023 (a)).
//
// The paint side, not the render thread, decides every slot: the cache lives with the
// channel on the thread that writes it (the stroke worker, or the level worker after a
// command; one at a time, ADR-011) and writes its decisions into the GpuWork it is building
// (gpu_work.h). The GPU pool is a cache of the CPU tiles (the CPU document stays the
// authority between strokes), so a resident tile may be dropped at any time it is not in
// use and uploaded again later.
//
// Entries:
//   - layer tiles, by (layer id, key): uploaded from the CPU tile the first time a work
//     needs them (an unallocated CPU tile clears the slot to zero instead);
//   - composite tiles, by key (layer id 0: real layer ids start at 1): written by the
//     composite pass, never uploaded;
//   - scratch slots (a stroke's start copies): no key.
// A *pinned* entry is never evicted: the tiles a stroke paints and the composite tiles it
// made (the GPU holds their only up-to-date copy until the stroke's readback) and its start
// copies. Everything a work in progress refers to is also safe: entries used by the current
// work (since beginWork) are not evicted while it is built.
//
// Room: the pool grows by doubling from 64 slots up to `maxSlots` (the engine's budget,
// RenderInfo); when it is full, the least recently used unpinned entries not used by the
// current work are evicted, a quarter of the resident ones at a time. If nothing can be
// evicted the request fails (kGpuNone) and the caller paints on the CPU instead.
//
// invalidate() forgets every entry (the CPU changed tiles behind the cache's back: undo,
// redo, a layer command, a loaded document; or the GPU lost its pools): the next work is
// marked `fresh`. Pinned entries must not exist then (no stroke in progress).

#include "paint/gpu_work.h"
#include "paint/tiled_texture.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace cre::paint {

class GpuTileCache {
  public:
    static constexpr uint32_t kInitialSlots = 64;

    GpuTileCache(const TextureFormat& format, uint32_t maxSlots);

    const std::shared_ptr<const GpuChannel>& channel() const { return m_channel; }
    const TextureFormat& format() const { return m_format; }
    std::size_t tileBytes() const { return m_tileBytes; }
    uint32_t maxSlots() const { return m_maxSlots; }
    void setMaxSlots(uint32_t count) { m_maxSlots = count > m_capacity ? count : m_capacity; }
    uint32_t capacity() const { return m_capacity; }
    std::size_t residentCount() const { return m_entries.size(); }

    void invalidate();
    bool fresh() const { return m_fresh; }

    // Starts and ends building `work`: sets its channel and freshness, then the pool sizes.
    void beginWork(GpuWork& work);
    void endWork(GpuWork& work);

    // The slot of layer `layer`'s tile `key`, made resident from `cpuTile` (null: an all-zero
    // tile) if it is not; kGpuNone if there is no room.
    uint32_t layerSlot(uint32_t layer, TileKey key, const Tile* cpuTile, GpuWork& work);
    // The slot of the composite tile `key` (its contents are whatever the last composite
    // pass wrote there, or garbage); kGpuNone if there is no room.
    uint32_t compositeSlot(TileKey key, GpuWork& work);
    // A slot of no key, pinned until releaseScratch; kGpuNone if there is no room.
    uint32_t scratchSlot(GpuWork& work);
    void releaseScratch(uint32_t slot);

    // Pins or unpins an entry's slot (layer 0: the composite tile).
    void pin(uint32_t layer, TileKey key, bool pinned);
    // Unpins every entry (a stroke ended).
    void unpinAll();

    // A stroke's masks: slots of a second pool, cleared to zero when handed out, all given
    // back at once when the stroke ends. kGpuNone past the budget.
    uint32_t maskSlot(GpuWork& work);
    void releaseMasks() { m_masksUsed = 0; }
    uint32_t maskCapacity() const { return m_maskCapacity; }

  private:
    struct Entry {
        uint32_t slot = kGpuNone;
        uint64_t lastUse = 0;
        bool pinned = false;
    };
    using Id = std::pair<uint32_t, TileKey>; // (layer id, 0 for the composite; key)

    uint32_t take(); // a free slot, growing or evicting; kGpuNone if none
    bool evict();    // frees some slots; false if nothing can go
    Entry* touch(const Id& id);

    TextureFormat m_format;
    std::size_t m_tileBytes = 0;
    std::shared_ptr<GpuChannel> m_channel;
    uint32_t m_maxSlots = 0;
    uint32_t m_capacity = 0;
    std::vector<uint32_t> m_free;
    std::map<Id, Entry> m_entries;
    std::vector<uint32_t> m_scratch; // pinned scratch slots in use
    uint64_t m_work = 0;             // the current work's number (entries used by it are kept)
    bool m_fresh = true;
    uint32_t m_maskCapacity = 0;
    uint32_t m_masksUsed = 0;
};

} // namespace cre::paint
