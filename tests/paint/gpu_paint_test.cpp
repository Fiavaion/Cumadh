// The GPU painter's CPU half (ARCHITECTURE ADR-023): the tile cache, the packed pass, and a
// GPU stroke's bookkeeping (slots, batches, readbacks while it goes on, pen-up) against the CPU
// stroke, with a stand-in for the GPU that answers every readback with the CPU reference's
// tiles. The shaders themselves are checked against the CPU by `cumadh --smoke-gpu-paint`.

#include "core/math/worker_pool.h"
#include "paint/gpu_paint_pass.h"
#include "paint/gpu_paint_stroke.h"
#include "paint/gpu_tile_cache.h"
#include "paint/paint_stroke.h"
#include "paint_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

namespace cumadh::paint {
namespace {

using test::makeFixture;
using test::makePlane;

constexpr int kSide = 512;
const TextureFormat kRgba8{PixelType::UInt8, 4, ColorSpace::Srgb};

// A budget whose pools hold `slots` tiles of `format` each (the total twice that, so the
// tile headroom does not bind).
std::shared_ptr<GpuMemoryBudget> slotBudget(const TextureFormat& format, uint32_t slots) {
    const uint64_t pool = uint64_t{slots} * tileByteSize(format);
    return std::make_shared<GpuMemoryBudget>(2 * pool, pool);
}

Tile filled(const TextureFormat& format, float value) {
    Tile tile(format);
    for (int texel = 0; texel < kTileTexels; ++texel) {
        tile.store(texel, {value, value * 0.5f, 0.25f, 0.75f});
    }
    return tile;
}

TEST_CASE("GPU tile cache: slots grow by doubling and residents are reused", "[paint][gpu]") {
    GpuTileCache cache(kRgba8, slotBudget(kRgba8, 1000));
    GpuWork work;
    cache.beginWork(work);
    CHECK(work.fresh);
    const Tile painted = filled(kRgba8, 0.5f);
    const uint32_t a = cache.layerSlot(1, {1001, 0}, &painted, work);
    const uint32_t b = cache.layerSlot(1, {1001, 1}, nullptr, work); // empty: cleared, not uploaded
    CHECK(cache.layerSlot(1, {1001, 0}, &painted, work) == a);       // resident: no second upload
    cache.endWork(work);
    CHECK(a != b);
    CHECK(work.uploadSlots == std::vector<uint32_t>{a});
    CHECK(work.uploadBytes.size() == tileByteSize(kRgba8));
    CHECK(work.zeroSlots == std::vector<uint32_t>{b});
    CHECK(work.poolSlots == GpuTileCache::kInitialSlots);
    std::vector<std::byte> expected(tileByteSize(kRgba8));
    std::memcpy(expected.data(), painted.uint8Samples()->data(), expected.size());
    CHECK(work.uploadBytes == expected);

    GpuWork next;
    cache.beginWork(next);
    CHECK_FALSE(next.fresh); // the last work was not empty: it was posted
    for (uint32_t i = 2; i < 100; ++i) {
        REQUIRE(cache.layerSlot(2, {1001, i}, nullptr, next) != kGpuNone);
    }
    cache.endWork(next);
    CHECK(next.poolSlots == 128); // doubled once
}

TEST_CASE("GPU tile cache: a full pool evicts the oldest entries but never pinned or in-use ones",
          "[paint][gpu]") {
    GpuTileCache cache(kRgba8, slotBudget(kRgba8, 64));
    GpuWork first;
    cache.beginWork(first);
    for (uint32_t i = 0; i < 64; ++i) {
        REQUIRE(cache.layerSlot(1, {1001, i}, nullptr, first) != kGpuNone);
    }
    cache.pin(1, {1001, 0}, true);
    // Everything was used by this work: nothing may go yet.
    CHECK(cache.layerSlot(1, {1001, 64}, nullptr, first) == kGpuNone);
    cache.endWork(first);

    GpuWork second;
    cache.beginWork(second);
    const uint32_t slot = cache.layerSlot(1, {1001, 64}, nullptr, second);
    CHECK(slot != kGpuNone); // the oldest unpinned entries went
    cache.endWork(second);
    CHECK(cache.residentCount() <= 64);
    // The pinned entry kept its slot: asking again uploads nothing.
    GpuWork third;
    cache.beginWork(third);
    const Tile tile = filled(kRgba8, 0.1f);
    cache.layerSlot(1, {1001, 0}, &tile, third);
    CHECK(third.uploadSlots.empty());
    CHECK(third.zeroSlots.empty());
}

TEST_CASE("GPU tile cache: invalidating forgets every tile and makes the next work fresh", "[paint][gpu]") {
    GpuTileCache cache(kRgba8, slotBudget(kRgba8, 256));
    GpuWork work;
    cache.beginWork(work);
    const Tile tile = filled(kRgba8, 0.3f);
    cache.layerSlot(1, {1001, 3}, &tile, work);
    cache.endWork(work);
    cache.invalidate();
    GpuWork again;
    cache.beginWork(again);
    CHECK(again.fresh);
    cache.layerSlot(1, {1001, 3}, &tile, again);
    CHECK(again.uploadSlots.size() == 1); // uploaded again
    GpuWork empty;
    cache.endWork(again);
    cache.invalidate();
    cache.beginWork(empty);
    cache.endWork(empty);
    GpuWork afterEmpty;
    cache.beginWork(afterEmpty);
    CHECK(afterEmpty.fresh); // an empty work is never posted: the next one must still say fresh
}

TEST_CASE("GPU tile cache: masks are cleared when handed out and refused past the budget", "[paint][gpu]") {
    GpuTileCache cache(kRgba8, slotBudget(kRgba8, 64));
    GpuWork work;
    cache.beginWork(work);
    for (uint32_t i = 0; i < 64; ++i) {
        REQUIRE(cache.maskSlot(work) == i);
    }
    CHECK(cache.maskSlot(work) == kGpuNone);
    CHECK(work.zeroMasks.size() == 64);
    cache.releaseMasks();
    CHECK(cache.maskSlot(work) == 0);
}

TEST_CASE("GPU paint pass: the header points at tiles, triangles, bins and dabs as the shader reads them",
          "[paint][gpu]") {
    const auto fixture = makeFixture(makePlane(16), kSide);
    DabTriangles triangles;
    std::vector<uint32_t> faces;
    for (uint32_t f = 0; f < 40; ++f) {
        faces.push_back(f);
    }
    triangles.build(fixture->mesh, faces, kSide, 2);
    REQUIRE(!triangles.tiles().empty());
    std::vector<GpuPassTile> slots(triangles.tiles().size());
    for (std::size_t i = 0; i < slots.size(); ++i) {
        slots[i] = {static_cast<uint32_t>(10 + i), kGpuNone, static_cast<uint32_t>(i)};
    }
    GpuPassDab dab;
    dab.centre = {0.25f, 0.1f, 0.0f};
    dab.radius = 0.2f;
    dab.inverseRadius = 5.0f;
    dab.strength = 0.75f;
    const sculpt::FalloffLut falloff(sculpt::FalloffCurve{});
    GpuPassSetup setup;
    setup.side = kSide;
    setup.padding = 2;
    setup.batch = true;
    setup.falloff = &falloff;
    GpuPaintPass pass;
    WorkerPool pool(4);
    packPaintPass(setup, std::span<const GpuPassDab>(&dab, 1), triangles, slots, fixture->coverage, {}, pass,
                  &pool);
    GpuPaintPass serial;
    packPaintPass(setup, std::span<const GpuPassDab>(&dab, 1), triangles, slots, fixture->coverage, {},
                  serial);
    CHECK(pass.words == serial.words); // the pool does not change a word
    const std::vector<uint32_t>& w = pass.words;
    namespace g = gpu_pass;
    CHECK(w[g::kTileCount] == triangles.tiles().size());
    CHECK(w[g::kSide] == static_cast<uint32_t>(kSide));
    CHECK(w[g::kDabCount] == 1);
    const uint32_t tile = w[g::kTiles];
    CHECK(w[tile] == static_cast<uint32_t>(triangles.tiles()[0].udim));
    CHECK(w[tile + 1] == triangles.tiles()[0].index);
    CHECK(w[tile + 4] == 10);       // the layer's slot
    CHECK(w[tile + 5] == kGpuNone); // no stroke-start copy
    CHECK(w[tile + 8] == triangles.trianglesOf(0).size());
    const uint32_t firstBin = w[w[g::kBins] + w[tile + 7]];
    CHECK(firstBin == triangles.trianglesOf(0)[0]);
    const UvTriangle& tri = triangles.triangles()[firstBin];
    const uint32_t record = w[g::kTriangles] + firstBin * gpu_layout::kTriangleWords;
    CHECK(std::bit_cast<float>(w[record]) == tri.t[0].x);
    CHECK(std::bit_cast<float>(w[record + 6]) == tri.area);
    CHECK(std::bit_cast<float>(w[record + 8]) == tri.p[0].x);
    CHECK(std::bit_cast<float>(w[w[g::kDabs] + 5]) == 0.75f);
    CHECK(std::bit_cast<float>(w[w[g::kFalloff]]) == falloff.values[0]);
}

// ---- A GPU stroke's bookkeeping against the CPU stroke -----------------------------------

// Stands in for the GPU: remembers which key each slot holds (the passes' tiles, the displayed
// composites) and answers every readback with the CPU reference's tiles for those keys.
struct FakeGpu {
    const TiledTexture* layer = nullptr;
    const TiledTexture* composite = nullptr;
    int side = kSide;
    std::map<uint32_t, TileKey> live;
    std::map<uint32_t, TileKey> composites;
    std::size_t asyncReadbacks = 0;

    void run(GpuWork& work) {
        for (const GpuPaintPass& pass : work.passes) {
            const uint32_t tiles = pass.words[gpu_pass::kTiles];
            for (uint32_t t = 0; t < pass.tileCount; ++t) {
                const uint32_t r = tiles + t * gpu_layout::kTileWords;
                live[pass.words[r + 4]] = {static_cast<int32_t>(pass.words[r]), pass.words[r + 1]};
            }
        }
        const int perSide = side / kTileSide;
        for (const GpuDisplayTile& display : work.displays) {
            if (display.slot != kGpuNone) {
                composites[display.slot] = {display.udim,
                                            static_cast<uint32_t>(display.by * perSide + display.bx)};
            }
        }
        if (!work.readback) {
            return;
        }
        asyncReadbacks += work.readbackAsync ? 1 : 0;
        std::vector<std::byte> bytes;
        const std::size_t tileBytes = tileByteSize(layer->format());
        for (const uint32_t slot : work.readbackSlots) {
            const Tile* tile = nullptr;
            if (const auto it = live.find(slot); it != live.end()) {
                tile = layer->find(it->second);
            } else {
                tile = composite->find(composites.at(slot));
            }
            const std::size_t at = bytes.size();
            bytes.resize(at + tileBytes);
            if (tile != nullptr) {
                std::memcpy(bytes.data() + at, tile->uint8Samples()->data(), tileBytes);
            }
        }
        work.readback->complete(std::move(bytes));
    }
};

std::vector<input::PointerSample> loopSamples() {
    std::vector<input::PointerSample> samples;
    for (int i = 0; i < 40; ++i) {
        const float t = static_cast<float>(i) / 39.0f;
        input::PointerSample s;
        s.timeSeconds = 1.0 + 0.005 * i;
        // Out and back over the plane: the way back paints tiles read back on the way out.
        const float along = t < 0.6f ? t / 0.6f : (1.0f - t) / 0.4f * 0.7f;
        s.position = {120.0f + 280.0f * along, 260.0f - 20.0f * std::sin(6.0f * t)};
        s.pressure = 0.7f;
        s.phase = i == 0 ? input::PointerPhase::Press : input::PointerPhase::Move;
        s.buttons = 1;
        samples.push_back(s);
    }
    return samples;
}

void prefill(ChannelStack& stack, uint32_t layer, uint32_t firstTile, uint32_t tiles) {
    for (uint32_t i = firstTile; i < firstTile + tiles; ++i) {
        stack.layer(layer)->texels.put({1001, i}, nullptr);
        Tile tile = filled(stack.format(), 0.1f * static_cast<float>(i % 7));
        stack.layer(layer)->texels.put({1001, i}, &tile);
    }
}

TEST_CASE(
    "GPU stroke: its readbacks, while it goes on and at pen-up, give the CPU stroke's document and undo "
    "record",
    "[paint][gpu]") {
    const auto fixture = makeFixture(makePlane(32), kSide);
    Camera camera = test::planeCamera();
    PaintSettings settings;
    settings.brush = PaintBrushKind::Paint;
    settings.preset = defaultPaintPreset(PaintBrushKind::Paint);
    settings.preset.size = 40.0f;
    settings.colour = {0.9f, 0.2f, 0.1f, 1.0f};
    const Vec2 viewport{512.0f, 512.0f};

    const auto makeStack = [&](uint32_t& top) {
        auto stack = std::make_unique<ChannelStack>(PaintChannel::Diffuse, kSide, kRgba8);
        const uint32_t bottom = stack->addLayer("bottom");
        top = stack->addLayer("top");
        prefill(*stack, bottom, 0, 64);
        prefill(*stack, top, 20, 10);
        stack->recompositeAll();
        return stack;
    };
    uint32_t cpuTop = 0;
    const auto cpu = makeStack(cpuTop);
    const test::Snapshot cpuBefore = test::snapshotOf(cpu->layer(cpuTop)->texels);
    std::unique_ptr<PaintStrokeDelta> cpuDelta;
    {
        PaintStroke stroke(*cpu, cpuTop, fixture->mesh, *fixture->bvh, fixture->coverage, settings, camera);
        REQUIRE(stroke.begin());
        stroke.setDeferred(true);
        const auto samples = loopSamples();
        for (std::size_t i = 0; i < samples.size(); ++i) {
            stroke.add(samples[i], viewport);
            if (i % 3 == 2) {
                stroke.resolve();
            }
        }
        cpuDelta = stroke.finish("cpu");
        cpu->updateComposite();
    }
    REQUIRE(cpuDelta);

    uint32_t gpuTop = 0;
    const auto gpu = makeStack(gpuTop);
    GpuTileCache cache(kRgba8, slotBudget(kRgba8, 1u << 16));
    FakeGpu fake;
    fake.layer = &cpu->layer(cpuTop)->texels;
    fake.composite = &cpu->composite();
    WorkerPool pool(3);
    GpuPaintStroke stroke(*gpu, gpuTop, fixture->mesh, *fixture->bvh, fixture->coverage, settings, camera,
                          cache, &pool);
    REQUIRE(stroke.begin());
    const auto samples = loopSamples();
    for (std::size_t i = 0; i < samples.size(); ++i) {
        stroke.add(samples[i], viewport);
        if (i % 3 == 2) {
            GpuWork work;
            REQUIRE(stroke.build(work));
            fake.run(work);
            // Nothing reaches the document while the stroke goes on.
            CHECK(test::matches(gpu->layer(gpuTop)->texels, cpuBefore));
        }
    }
    GpuWork last;
    REQUIRE(stroke.finish(last));
    REQUIRE(last.readback);
    CHECK_FALSE(last.readbackAsync); // pen-up waits for its last tiles
    fake.run(last);
    CHECK(fake.asyncReadbacks > 0); // some tiles came back while it went on
    REQUIRE(stroke.collect(std::chrono::seconds(10)));
    const std::unique_ptr<PaintStrokeDelta> delta = stroke.apply("gpu");
    REQUIRE(delta);
    // The stroke's masks went back: a painter that kept them would run out after a few
    // strokes and paint every later one twice (M4 review B2: the mutant survived).
    CHECK(cache.maskCapacity() > 0);
    CHECK(cache.masksInUse() == 0);

    CHECK(test::matches(gpu->layer(gpuTop)->texels, test::snapshotOf(cpu->layer(cpuTop)->texels)));
    CHECK(test::matches(gpu->composite(), test::snapshotOf(cpu->composite())));
    REQUIRE(delta->changes().size() == cpuDelta->changes().size());
    for (std::size_t i = 0; i < delta->changes().size(); ++i) {
        CHECK(delta->changes()[i].key == cpuDelta->changes()[i].key);
        CHECK(sameContent(delta->changes()[i].before.get(), cpuDelta->changes()[i].before.get()));
        CHECK(sameContent(delta->changes()[i].after.get(), cpuDelta->changes()[i].after.get()));
    }
    delta->undo();
    CHECK(test::matches(gpu->layer(gpuTop)->texels, cpuBefore));
    CHECK_FALSE(stroke.active());
}

TEST_CASE("GPU stroke: abandoning it leaves the document as at its start and the cache empty",
          "[paint][gpu]") {
    const auto fixture = makeFixture(makePlane(16), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, kRgba8);
    const uint32_t layer = stack.addLayer("paint");
    prefill(stack, layer, 0, 16);
    const test::Snapshot before = test::snapshotOf(stack.layer(layer)->texels);
    GpuTileCache cache(kRgba8, slotBudget(kRgba8, 4096));
    PaintSettings settings;
    settings.preset.size = 60.0f;
    GpuPaintStroke stroke(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, settings,
                          test::planeCamera(), cache);
    REQUIRE(stroke.begin());
    stroke.addWorldDab({0.5f, 0.5f, 0.0f}, 0.2f, 1.0f, {512.0f, 512.0f});
    GpuWork work;
    REQUIRE(stroke.build(work));
    CHECK_FALSE(work.passes.empty());
    CHECK_FALSE(stroke.touchedKeys().empty());
    stroke.abandon();
    CHECK_FALSE(stroke.active());
    CHECK(test::matches(stack.layer(layer)->texels, before));
    CHECK(cache.residentCount() == 0);
    GpuWork next;
    cache.beginWork(next);
    CHECK(next.fresh);
}

TEST_CASE("GPU stroke: a stroke too large for the tile budget fails to build", "[paint][gpu]") {
    const auto fixture = makeFixture(makePlane(16), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, kRgba8);
    const uint32_t layer = stack.addLayer("paint");
    GpuTileCache cache(kRgba8, slotBudget(kRgba8, 8)); // fewer slots than one dab's tiles
    PaintSettings settings;
    GpuPaintStroke stroke(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, settings,
                          test::planeCamera(), cache);
    REQUIRE(stroke.begin());
    stroke.addWorldDab({0.5f, 0.5f, 0.0f}, 0.45f, 1.0f, {512.0f, 512.0f});
    GpuWork work;
    CHECK_FALSE(stroke.build(work));
}

TEST_CASE("GPU stroke: a failed readback stops the stroke at its next batch", "[paint][gpu]") {
    const auto fixture = makeFixture(makePlane(32), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, kRgba8);
    const uint32_t layer = stack.addLayer("paint");
    GpuTileCache cache(kRgba8, slotBudget(kRgba8, 1u << 16));
    PaintSettings settings;
    settings.preset.size = 40.0f;
    GpuPaintStroke stroke(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, settings,
                          test::planeCamera(), cache);
    REQUIRE(stroke.begin());
    const auto samples = loopSamples();
    bool failed = false;
    for (std::size_t i = 0; i < samples.size() && !failed; ++i) {
        stroke.add(samples[i], {512.0f, 512.0f});
        if (i % 3 != 2) {
            continue;
        }
        GpuWork work;
        if (!stroke.build(work)) {
            failed = true;
            break;
        }
        if (work.readback) {
            work.readback->fail("lost"); // the render thread went away
        }
    }
    CHECK(failed);
}

} // namespace
} // namespace cumadh::paint
