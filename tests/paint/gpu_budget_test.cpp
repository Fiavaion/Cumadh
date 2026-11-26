// The one GPU paint budget (paint/gpu_budget.h; ARCHITECTURE ADR-023 "Memory budget", M4
// review B2): tile caches reserve every growth in the ledger the engine allocates by, tile
// pools leave headroom for masks and pyramids, a refused growth changes nothing, and a
// stroke on a GPU whose pool limit is its whole budget (a 4 GB card) stays on the GPU.

#include "paint/gpu_budget.h"
#include "paint/gpu_paint_stroke.h"
#include "paint/gpu_tile_cache.h"
#include "paint_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace cumadh::paint {
namespace {

using test::makeFixture;
using test::makePlane;

constexpr int kSide = 512;
const TextureFormat kRgba8{PixelType::UInt8, 4, ColorSpace::Srgb};
const uint64_t kTile = tileByteSize(kRgba8); // 16 KB, the same as a mask slot

// Fills `cache` with resident tiles of another layer, each from a finished work, until the
// pool cannot grow: what a session leaves in the pools before the next stroke.
void fillPool(GpuTileCache& cache) {
    uint32_t index = 0;
    int unchanged = 0;
    for (int round = 0; round < 64 && unchanged < 2; ++round) {
        GpuWork work;
        cache.beginWork(work);
        const uint32_t before = cache.capacity();
        for (uint32_t i = 0; i < 64; ++i, ++index) {
            if (cache.layerSlot(99, {1001, index}, nullptr, work) == kGpuNone) {
                break;
            }
        }
        cache.endWork(work);
        unchanged = cache.capacity() == before ? unchanged + 1 : 0;
    }
}

// A stroke of one dab, built once: true if it fits on the GPU.
bool strokeFits(GpuTileCache& cache, ChannelStack& stack, uint32_t layer) {
    const auto fixture = makeFixture(makePlane(16), kSide);
    PaintSettings settings; // Paint Brush: capped, so it needs a mask per tile
    GpuPaintStroke stroke(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, settings,
                          test::planeCamera(), cache);
    REQUIRE(stroke.begin());
    stroke.addWorldDab({0.5f, 0.5f, 0.0f}, 0.15f, 1.0f, {512.0f, 512.0f});
    GpuWork work;
    const bool built = stroke.build(work);
    if (built) {
        // What the engine will allocate for this work is what the ledger holds for it.
        CHECK(uint64_t{work.poolSlots} * kTile + uint64_t{work.maskSlots} * kMaskTileBytes <=
              cache.budget()->used());
        CHECK(cache.budget()->used() <= cache.budget()->total());
    }
    stroke.abandon();
    return built;
}

} // namespace

TEST_CASE("GPU budget: tile pools stop at the headroom and every byte goes back", "[paint][gpu][budget]") {
    const auto ledger = std::make_shared<GpuMemoryBudget>(256 * kTile, 256 * kTile);
    {
        GpuTileCache cache(kRgba8, ledger);
        fillPool(cache);
        // Tiles take at most three quarters; the rest is for masks and pyramids.
        CHECK(uint64_t{cache.capacity()} * kTile <= ledger->tileLimit());
        CHECK(cache.capacity() == 192);
        CHECK(ledger->used() == uint64_t{cache.capacity()} * kTile);
        GpuWork work;
        cache.beginWork(work);
        CHECK(cache.maskSlot(work) != kGpuNone); // the headroom is there for them
        cache.endWork(work);
        CHECK(ledger->used() ==
              uint64_t{cache.capacity()} * kTile + uint64_t{cache.maskCapacity()} * kMaskTileBytes);
        // Masks may take the rest but a thirty-second, which a display pyramid can still have.
        GpuWork masks;
        cache.beginWork(masks);
        while (cache.maskSlot(masks) != kGpuNone) {
        }
        cache.endWork(masks);
        CHECK(ledger->used() <= ledger->maskLimit());
        CHECK(ledger->reserve(ledger->total() / 64)); // what the engine's pyramid asks for
        ledger->release(ledger->total() / 64);
        cache.releaseMasks();
        cache.reset();
        CHECK(ledger->used() == 0);
        CHECK(cache.capacity() == 0);
        fillPool(cache);
        CHECK(ledger->used() > 0);
    }
    CHECK(ledger->used() == 0); // a cache that goes gives its pools back
}

TEST_CASE("GPU budget: channels share one ledger and a refused growth changes nothing",
          "[paint][gpu][budget]") {
    const auto ledger = std::make_shared<GpuMemoryBudget>(256 * kTile, 256 * kTile);
    GpuTileCache first(kRgba8, ledger);
    GpuTileCache second(kRgba8, ledger);
    fillPool(first);
    const uint64_t used = ledger->used();
    // The first channel holds all the tile room: the second cannot grow and has nothing to
    // evict, so it is refused, and its capacity and the account stay as they were.
    GpuWork work;
    second.beginWork(work);
    CHECK(second.layerSlot(1, {1001, 0}, nullptr, work) == kGpuNone);
    second.endWork(work);
    CHECK(second.capacity() == 0);
    CHECK(work.poolSlots == 0);
    CHECK(ledger->used() == used);
    // Once the first gives its pools back, the second grows.
    first.reset();
    GpuWork again;
    second.beginWork(again);
    CHECK(second.layerSlot(1, {1001, 0}, nullptr, again) != kGpuNone);
    second.endWork(again);
    CHECK(ledger->used() == uint64_t{second.capacity()} * kTile);
}

TEST_CASE("GPU budget: on a GPU whose pool limit is its whole budget a stroke stays on the GPU",
          "[paint][gpu][budget]") {
    // A 4 GB card: half the heap is 2 GB and one pool may be 2 GB, so the per-pool limit is
    // the whole budget (the review's probe: every job past the total was refused and every
    // stroke painted twice). Scaled down to 256 tiles; and the control, pool = budget / 2.
    for (const uint64_t pool : {256 * kTile, 128 * kTile}) {
        INFO("pool " << pool / kTile << " tiles of a 256-tile budget");
        const auto ledger = std::make_shared<GpuMemoryBudget>(256 * kTile, pool);
        GpuTileCache cache(kRgba8, ledger);
        ChannelStack stack(PaintChannel::Diffuse, kSide, kRgba8);
        const uint32_t layer = stack.addLayer("paint");
        fillPool(cache); // the pool as full as the budget lets it be
        CHECK(strokeFits(cache, stack, layer));
        CHECK(strokeFits(cache, stack, layer)); // and again: nothing leaked
        CHECK(ledger->used() <= ledger->total());
    }
}

TEST_CASE("GPU budget: a job refused for the budget is a budget failure and not a lost one",
          "[paint][gpu][budget]") {
    for (const GpuReadback::Failure kind : {GpuReadback::Failure::Budget, GpuReadback::Failure::Lost}) {
        const auto fixture = makeFixture(makePlane(16), kSide);
        ChannelStack stack(PaintChannel::Diffuse, kSide, kRgba8);
        const uint32_t layer = stack.addLayer("paint");
        GpuTileCache cache(kRgba8, std::make_shared<GpuMemoryBudget>(4096 * kTile, 4096 * kTile));
        PaintSettings settings;
        GpuPaintStroke stroke(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, settings,
                              test::planeCamera(), cache);
        REQUIRE(stroke.begin());
        stroke.addWorldDab({0.5f, 0.5f, 0.0f}, 0.15f, 1.0f, {512.0f, 512.0f});
        GpuWork work;
        REQUIRE(stroke.finish(work));
        REQUIRE(work.readback);
        work.readback->fail("refused", kind); // what the engine does with a refused job
        CHECK_FALSE(stroke.collect(std::chrono::milliseconds(10)));
        CHECK(stroke.lost() == (kind == GpuReadback::Failure::Lost));
        const uint64_t serial = cache.channel()->serial;
        stroke.abandon();
        // Abandoning starts the cache over in new pools: the engine lets the old ones go.
        CHECK(cache.capacity() == 0);
        CHECK(cache.channel()->serial != serial);
        CHECK(cache.budget()->used() == 0);
    }
}

} // namespace cumadh::paint
