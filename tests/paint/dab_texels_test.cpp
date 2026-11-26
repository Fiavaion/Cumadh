// Dab to texels: which texels a dab paints and with what weight, seam padding, and the
// same bits on any number of threads (paint/dab_texels.h, paint/paint_stroke.h; ADR-019).

#include "paint/paint_stroke.h"
#include "paint_test_support.h"

#include "core/math/worker_pool.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

namespace cumadh::paint {
namespace {

using test::makeFixture;
using test::makePlane;
using test::texelOf;

constexpr int kSide = 512;

// The world point at the centre of texel (x, y) of the identity-UV plane.
Vec3 texelCentre(int x, int y) {
    return {(static_cast<float>(x) + 0.5f) / kSide, 1.0f - (static_cast<float>(y) + 0.5f) / kSide, 0.0f};
}

// Paints one world dab with `settings` on a new layer of `stack` and returns the layer.
uint32_t paintOneDab(ChannelStack& stack, const test::PaintFixture& fixture, const PaintSettings& settings,
                     Vec3 centre, float radius, float strength = 1.0f) {
    const uint32_t layer = stack.addLayer("paint");
    PaintStroke stroke(stack, layer, fixture.mesh, *fixture.bvh, fixture.coverage, settings,
                       test::planeCamera());
    REQUIRE(stroke.begin());
    stroke.applyWorldDab(centre, radius, strength);
    REQUIRE(stroke.finish("Paint") != nullptr);
    return layer;
}

TEST_CASE("Dab on a UV plane: exactly the texels within the radius with the falloff weight", "[paint][dab]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    PaintSettings settings;
    settings.colour = {1.0f, 0.5f, 0.25f, 1.0f};
    const Vec3 centre{0.5f, 0.5f, 0.0f};
    const float radius = 0.1f;
    const uint32_t layer = paintOneDab(stack, *fixture, settings, centre, radius);

    const sculpt::FalloffLut falloff(settings.preset.falloff);
    int painted = 0;
    int checked = 0;
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            const float d = length(texelCentre(x, y) - centre);
            const Rgba t = texelOf(stack, layer, x, y);
            painted += t.a > 0.0f ? 1 : 0;
            if (d < radius - 1e-4f) {
                ++checked;
                REQUIRE(t.a == Catch::Approx(falloff.sample(d / radius)).margin(2e-5));
                if (t.a > 0.0f) {
                    REQUIRE(t.r == Catch::Approx(1.0f));
                    REQUIRE(t.g == Catch::Approx(0.5f));
                    REQUIRE(t.b == Catch::Approx(0.25f));
                }
            } else if (d > radius + 1e-4f) {
                REQUIRE(t == Rgba{});
            }
        }
    }
    // About pi r^2 texels: 0.1 x 512 = 51.2 texels of radius.
    CHECK(checked > 8000);
    CHECK(painted <= 3.1416 * 51.3 * 51.3);
    CHECK(texelOf(stack, layer, 256, 256).a > 0.99f); // next to the centre
}

TEST_CASE("Dab on a UV plane: the dab marks its tiles dirty and the composite shows it", "[paint][dab]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide);
    const uint32_t layer = paintOneDab(stack, *fixture, PaintSettings{}, {0.5f, 0.5f, 0.0f}, 0.05f);
    const std::vector<TileKey> updated = stack.updateComposite();
    // Every tile with paint was updated (and the tiles the dab looked at but left empty).
    for (const TileKey& key : stack.layer(layer)->texels.keys()) {
        CHECK(std::find(updated.begin(), updated.end(), key) != updated.end());
    }
    CHECK(stack.composite().keys() == stack.layer(layer)->texels.keys());
    CHECK(test::compositeIsFull(stack));
}

// Two UV islands: the plane's left half (world x < 0.5) at u = 0.8 x, its right half
// mirrored to the right of it, u = 0.4 + gap + 0.8 (1 - x): the right island's border
// next to the left one is the world edge x = 1, far from the seam at x = 0.5.
Mesh twoIslands(float gap) {
    return makePlane(20, [gap](uint32_t column, Vec3 p) {
        return column < 10 ? Vec2{0.8f * p.x, p.y} : Vec2{0.4f + gap + 0.8f * (1.0f - p.x), p.y};
    });
}

// The row of texels through world y = 0.5 (v = 0.5): texel centre y = 255.5.
constexpr int kRow = 255;

TEST_CASE("Seam padding: paint runs past an island's border by the padding and no further", "[paint][seam]") {
    const auto fixture = makeFixture(twoIslands(0.2f), kSide);
    const Vec3 centre{0.35f, 0.5f, 0.0f};
    const float radius = 0.2f;
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    PaintSettings settings;
    settings.padding = 2;
    const uint32_t layer = paintOneDab(stack, *fixture, settings, centre, radius);

    // The left island ends at u = 0.4: X = 204.8. Texel 204 is inside, 205 and 206 are
    // within 2 texels of the border, 207 is not.
    CHECK(fixture->coverage.covered(1001, 204, kRow));
    CHECK_FALSE(fixture->coverage.covered(1001, 205, kRow));
    const sculpt::FalloffLut falloff(settings.preset.falloff);
    // The border's surface point: world (0.5, v) with v at the row's centre.
    const Vec3 border{0.5f, 1.0f - 255.5f / kSide, 0.0f};
    const float edgeWeight = falloff.sample(length(border - centre) / radius);
    REQUIRE(edgeWeight > 0.1f);
    CHECK(texelOf(stack, layer, 204, kRow).a > 0.0f);
    CHECK(texelOf(stack, layer, 205, kRow).a == Catch::Approx(edgeWeight).margin(1e-4));
    CHECK(texelOf(stack, layer, 206, kRow).a == Catch::Approx(edgeWeight).margin(1e-4));
    CHECK(texelOf(stack, layer, 207, kRow).a == 0.0f);
    // The other side of the seam (world x = 0.5, right island at u = 0.8 + 0.2 = 1.0)
    // is painted too, within its island: the dab reaches x up to 0.55.
    CHECK(texelOf(stack, layer, kSide - 1, kRow).a > 0.0f);
}

TEST_CASE("Seam padding: off leaves the gutter unpainted", "[paint][seam]") {
    const auto fixture = makeFixture(twoIslands(0.2f), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    PaintSettings settings;
    settings.padding = 0;
    const uint32_t layer = paintOneDab(stack, *fixture, settings, {0.35f, 0.5f, 0.0f}, 0.2f);
    CHECK(texelOf(stack, layer, 204, kRow).a > 0.0f);
    CHECK(texelOf(stack, layer, 205, kRow).a == 0.0f);
}

TEST_CASE("Seam padding: never paints a texel another island covers", "[paint][seam]") {
    // The right island starts 1.2 texels past the left one's border: X = 206.0, so texel
    // 206 (centre 206.5) is the right island's, 1.7 texels from the left island.
    const auto fixture = makeFixture(twoIslands(1.2f / kSide), kSide);
    REQUIRE(fixture->coverage.covered(1001, 206, kRow));
    REQUIRE_FALSE(fixture->coverage.covered(1001, 205, kRow));
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    PaintSettings settings;
    settings.padding = 2;
    const uint32_t layer = paintOneDab(stack, *fixture, settings, {0.35f, 0.5f, 0.0f}, 0.2f);
    CHECK(texelOf(stack, layer, 205, kRow).a > 0.0f);  // gutter
    CHECK(texelOf(stack, layer, 206, kRow).a == 0.0f); // the other island's (world x = 1)
}

TEST_CASE("Seam padding: the padding is a distance from the island not a square around it", "[paint][seam]") {
    // The plane in UV [0.25, 0.75]^2: its top-left corner (world (0, 1)) is texel corner
    // (128, 128). Texel (126, 126) is 2.12 texels from it, (127, 126) 1.58.
    const auto fixture = makeFixture(
        makePlane(8, [](uint32_t, Vec3 p) { return Vec2{0.25f + 0.5f * p.x, 0.25f + 0.5f * p.y}; }), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide, test::floatRgba());
    PaintSettings settings;
    settings.padding = 2;
    const uint32_t layer = paintOneDab(stack, *fixture, settings, {0.0f, 1.0f, 0.0f}, 0.2f);
    CHECK(texelOf(stack, layer, 128, 128).a > 0.0f);
    CHECK(texelOf(stack, layer, 127, 126).a > 0.0f);
    CHECK(texelOf(stack, layer, 126, 126).a == 0.0f);
    CHECK(texelOf(stack, layer, 126, 128).a > 0.0f); // straight out: 1.5 texels
}

// The alpha the viewport reads at a 4 k channel's island edge X (texel units) on row block
// `row0`, at mip level `level` of a box-filtered pyramid (render/texture_data.h), with
// bilinear filtering across the edge: the mean of each 2^level square, then a lerp.
float edgeAlphaAtMip(const ChannelStack& stack, uint32_t layer, float edgeX, int row0, int level) {
    const int block = 1 << level;
    const auto mipTexel = [&](int i) {
        float sum = 0.0f;
        for (int y = row0; y < row0 + block; ++y) {
            for (int x = i * block; x < (i + 1) * block; ++x) {
                sum += texelOf(stack, layer, x, y).a;
            }
        }
        return sum / static_cast<float>(block * block);
    };
    const float u = edgeX / static_cast<float>(block) - 0.5f;
    const int i = static_cast<int>(std::floor(u));
    const float f = u - static_cast<float>(i);
    return (1.0f - f) * mipTexel(i) + f * mipTexel(i + 1);
}

TEST_CASE("Seam padding: a 4 k channel's padding keeps island edges painted through the viewport's mips",
          "[paint][seam]") {
    // QA 2026-10: a light hairline along the tutorial head's UV seams through 4 k paint. The
    // composite is transparent past the padding, so the box-filtered mips pulled it into the
    // islands' edges: with 2 texels of padding the edge read 10-40 % unpainted from mip 1 up.
    constexpr int kSide4k = 4096;
    CHECK(seamPaddingFor(512) == 2);
    CHECK(seamPaddingFor(1024) == 4);
    CHECK(seamPaddingFor(2048) == 8);
    CHECK(seamPaddingFor(kSide4k) == 16);
    CHECK(seamPaddingFor(8192) == 16);
    const auto fixture = makeFixture(twoIslands(0.2f), kSide4k);
    const float edgeX = 0.4f * kSide4k; // the left island ends at u = 0.4
    const int row0 = kSide4k / 2;       // the rows just below v = 0.5
    const auto edgeAlpha = [&](int padding, int level) {
        ChannelStack stack(PaintChannel::Diffuse, kSide4k, test::floatRgba());
        PaintSettings settings;
        settings.preset.falloff = sculpt::FalloffCurve{}; // the straight line: smooth across the edge
        settings.padding = padding;
        const uint32_t layer = paintOneDab(stack, *fixture, settings, {0.47f, 0.5f, 0.0f}, 0.06f);
        // Relative to the island's own last texel, so the falloff's slope does not count.
        const float inside = texelOf(stack, layer, static_cast<int>(edgeX) - 1, row0).a;
        REQUIRE(inside > 0.3f);
        return edgeAlphaAtMip(stack, layer, edgeX, row0, level) / inside;
    };
    for (const int level : {1, 2, 3}) {
        INFO("mip level " << level);
        CHECK(edgeAlpha(seamPaddingFor(kSide4k), level) > 0.95f);
    }
    CHECK(edgeAlpha(2, 2) < 0.95f); // the old padding: the hairline
    CHECK(edgeAlpha(2, 3) < 0.85f);
}

TEST_CASE("Coverage: covered texels are those inside a UV triangle", "[paint][seam]") {
    const auto fixture = makeFixture(twoIslands(0.2f), kSide);
    // Left island: u in [0, 0.4] -> X < 204.8; right island: u in [0.6, 1.0] -> X >= 307.2.
    CHECK(fixture->coverage.covered(1001, 0, 0));
    CHECK(fixture->coverage.covered(1001, 204, 300));
    CHECK_FALSE(fixture->coverage.covered(1001, 250, 300));
    CHECK(fixture->coverage.covered(1001, 307, 10));
    CHECK_FALSE(fixture->coverage.covered(1001, 306, 10));
    CHECK(fixture->coverage.coveredTexels() == uint64_t{205 + 205} * kSide);
    // The same map on several threads.
    WorkerPool pool(4);
    const UvCoverage parallel = UvCoverage::build(fixture->mesh, kSide, &pool);
    CHECK(parallel.coveredTexels() == fixture->coverage.coveredTexels());
}

// A stroke across the plane drawn through the camera.
test::Snapshot strokeWithThreads(WorkerPool* pool, PaintBrushKind brush) {
    const auto fixture = makeFixture(makePlane(16), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide);
    const uint32_t layer = stack.addLayer("paint");
    PaintSettings settings;
    settings.brush = brush;
    settings.preset = defaultPaintPreset(brush);
    settings.preset.size = 60.0f;
    settings.colour = {0.9f, 0.3f, 0.1f, 1.0f};
    PaintStroke stroke(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, settings,
                       test::planeCamera(), pool);
    REQUIRE(stroke.begin());
    for (int i = 0; i <= 24; ++i) {
        input::PointerSample sample;
        sample.timeSeconds = 0.005 * i;
        sample.position = {150.0f + 5.0f * static_cast<float>(i), 250.0f + 2.0f * static_cast<float>(i)};
        sample.pressure = 0.4f + 0.015f * static_cast<float>(i);
        stroke.add(sample, {512.0f, 512.0f});
    }
    REQUIRE(stroke.finish("Paint") != nullptr);
    return test::snapshotOf(stack.layer(layer)->texels);
}

TEST_CASE("Paint stroke: the same bits on any number of threads", "[paint][dab]") {
    for (const PaintBrushKind brush : {PaintBrushKind::Paint, PaintBrushKind::Airbrush}) {
        const test::Snapshot reference = strokeWithThreads(nullptr, brush);
        REQUIRE(reference.size() > 4);
        for (const unsigned threads : {1u, 2u, 7u}) {
            WorkerPool pool(threads);
            const test::Snapshot other = strokeWithThreads(&pool, brush);
            REQUIRE(other.size() == reference.size());
            auto a = reference.begin();
            for (auto b = other.begin(); b != other.end(); ++a, ++b) {
                REQUIRE(a->first == b->first);
                REQUIRE(a->second == b->second);
            }
        }
    }
}

} // namespace
} // namespace cumadh::paint
