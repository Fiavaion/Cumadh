#pragma once

// The one account of GPU paint memory (ARCHITECTURE ADR-023 "Memory budget", amended by the
// M4 review B2). The paint engine (render thread) makes it from the device's limits; every
// channel's tile cache (gpu_tile_cache.h, on the writer thread) reserves its tile and mask
// pools here before it hands out a slot, and the engine reserves each channel's display
// pyramid here before it grows one. Nothing is allocated on the GPU that was not reserved
// first, so the engine never meets a job past the budget, and the cache never plans for
// room the engine would refuse. (Before, the cache was sized from the per-pool limit while
// the engine enforced a smaller total over pools, masks and pyramids: on GPUs with up to
// 4 GB of device-local memory every job past the total was refused and every stroke was
// painted twice, on the GPU and again on the CPU.)
//
// Tile pools may take the total less a headroom (a quarter) kept for the stroke masks and
// the pyramids; masks may take everything free but the last thirty-second, which only the
// pyramids use (a UDIM tile's pyramid is 87 KB at 8 k: without it a job past the masks
// would be refused for want of a few kilobytes). A stroke holds per painted tile its
// live tile, its start copy and (mostly) a composite tile in the tile pool and one mask, so
// its masks are at most a third of what it holds in tiles: a quarter of the total always
// leaves room for the masks of what three quarters can hold. A pool or mask buffer is also
// at most `poolLimit` (the device's storage buffer range, at most 2 GiB). Thread-safe:
// channels are written by different threads in turn.

#include <atomic>
#include <cstdint>

namespace cumadh::paint {

class GpuMemoryBudget {
  public:
    GpuMemoryBudget(uint64_t totalBytes, uint64_t poolLimitBytes)
        : m_total(totalBytes), m_poolLimit(poolLimitBytes < totalBytes ? poolLimitBytes : totalBytes) {}

    uint64_t total() const { return m_total; }
    uint64_t poolLimit() const { return m_poolLimit; }
    // What tile pools may hold together: the total less the headroom above.
    uint64_t tileLimit() const { return m_total - m_total / 4; }
    // What tile pools and masks may hold together.
    uint64_t maskLimit() const { return m_total - m_total / 32; }
    uint64_t used() const { return m_used.load(); }

    // Takes `bytes` if the total stays within `limit` (total() by default). False: nothing
    // was taken.
    bool reserve(uint64_t bytes) { return reserveWithin(bytes, m_total); }
    bool reserveTiles(uint64_t bytes) { return reserveWithin(bytes, tileLimit()); }
    bool reserveMasks(uint64_t bytes) { return reserveWithin(bytes, maskLimit()); }
    void release(uint64_t bytes) { m_used.fetch_sub(bytes); }

  private:
    bool reserveWithin(uint64_t bytes, uint64_t limit) {
        uint64_t used = m_used.load();
        do {
            if (bytes > limit || used > limit - bytes) {
                return false;
            }
        } while (!m_used.compare_exchange_weak(used, used + bytes));
        return true;
    }

    uint64_t m_total = 0;
    uint64_t m_poolLimit = 0;
    std::atomic<uint64_t> m_used{0};
};

} // namespace cumadh::paint
