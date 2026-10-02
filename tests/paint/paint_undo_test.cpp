// Paint undo: tile deltas restore every layer bit for bit over 100 mixed strokes, and
// merged records under the memory cap still do (paint/paint_delta.h; ADR-010, ADR-019).

#include "paint/paint_stroke.h"
#include "paint_test_support.h"

#include "core/undo/undo_stack.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <random>

namespace cre::paint {
namespace {

using test::makeFixture;
using test::makePlane;

constexpr int kSide = 512;

// FNV-1a over a texture's content: each non-zero tile's key and sample bytes, in key
// order (an all-zero tile counts as missing, as sameContent says).
uint64_t contentHash(const TiledTexture& texture) {
    uint64_t hash = 1469598103934665603ull;
    const auto mix = [&hash](const void* data, std::size_t bytes) {
        const auto* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < bytes; ++i) {
            hash = (hash ^ p[i]) * 1099511628211ull;
        }
    };
    for (const TileKey& key : texture.keys()) {
        const Tile& tile = *texture.find(key);
        if (tile.isZero()) {
            continue;
        }
        mix(&key.udim, sizeof key.udim);
        mix(&key.index, sizeof key.index);
        mix(tile.uint8Samples()->data(), tile.uint8Samples()->size());
    }
    return hash;
}

using State = std::array<uint64_t, 3>;

State stateOf(const ChannelStack& stack, const std::array<uint32_t, 3>& layers) {
    return {contentHash(stack.layer(layers[0])->texels), contentHash(stack.layer(layers[1])->texels),
            contentHash(stack.layer(layers[2])->texels)};
}

TEST_CASE("Paint undo: 100 mixed strokes undone and redone bit for bit", "[paint][undo]") {
    const auto relief = [](float x, float y) { return 0.03f * std::sin(20.0f * x) * std::cos(17.0f * y); };
    const auto fixture = makeFixture(makePlane(24, {}, relief), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide); // 8-bit sRGB: what Diffuse is painted in
    const std::array<uint32_t, 3> layers{stack.addLayer("a"), stack.addLayer("b"), stack.addLayer("c")};
    stack.setBlendMode(layers[1], BlendMode::Multiply);
    UndoStack history;
    std::vector<State> states{stateOf(stack, layers)};

    std::mt19937 random(2026);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const PaintBrushKind brushes[] = {PaintBrushKind::Paint, PaintBrushKind::Airbrush, PaintBrushKind::Eraser,
                                      PaintBrushKind::DryBrush, PaintBrushKind::Clone};
    int recorded = 0;
    for (int s = 0; s < 100; ++s) {
        PaintSettings settings;
        settings.brush = brushes[random() % 5];
        settings.preset = defaultPaintPreset(settings.brush);
        settings.colour = {unit(random), unit(random), unit(random), 1.0f};
        settings.cloneOffset = {unit(random) * 0.2f - 0.1f, unit(random) * 0.2f - 0.1f};
        settings.dryDepth = 0.05f;
        const uint32_t layer = layers[random() % 3];
        PaintStroke stroke(stack, layer, fixture->mesh, *fixture->bvh, fixture->coverage, settings,
                           test::planeCamera());
        REQUIRE(stroke.begin());
        const int dabs = 1 + static_cast<int>(random() % 4);
        for (int d = 0; d < dabs; ++d) {
            const Vec3 centre{0.1f + 0.8f * unit(random), 0.1f + 0.8f * unit(random), 0.0f};
            stroke.applyWorldDab(centre, 0.03f + 0.09f * unit(random), 0.2f + 0.8f * unit(random));
        }
        std::unique_ptr<PaintStrokeDelta> delta = stroke.finish("stroke");
        if (delta) {
            REQUIRE(history.push(std::move(delta)));
            states.push_back(stateOf(stack, layers));
            ++recorded;
        } else {
            REQUIRE(stateOf(stack, layers) == states.back()); // nothing changed
        }
    }
    REQUIRE(recorded > 80);
    REQUIRE(history.count() == static_cast<std::size_t>(recorded));

    for (int i = recorded; i > 0; --i) {
        REQUIRE(history.undo());
        INFO("after undoing to state " << i - 1);
        REQUIRE(stateOf(stack, layers) == states[static_cast<std::size_t>(i - 1)]);
    }
    for (int i = 1; i <= recorded; ++i) {
        REQUIRE(history.redo());
        INFO("after redoing to state " << i);
        REQUIRE(stateOf(stack, layers) == states[static_cast<std::size_t>(i)]);
    }
    stack.updateComposite();
    CHECK(test::compositeIsFull(stack));
}

// Paints `count` dabs along a line on `layer` and returns the stroke's record.
std::unique_ptr<PaintStrokeDelta> line(ChannelStack& stack, uint32_t layer, const test::PaintFixture& fixture,
                                       float y, PaintBrushKind brush = PaintBrushKind::Paint) {
    PaintSettings settings;
    settings.brush = brush;
    settings.preset = defaultPaintPreset(brush);
    settings.colour = {0.2f, 0.7f, 0.4f, 1.0f};
    PaintStroke stroke(stack, layer, fixture.mesh, *fixture.bvh, fixture.coverage, settings,
                       test::planeCamera());
    REQUIRE(stroke.begin());
    for (int i = 0; i < 6; ++i) {
        stroke.applyWorldDab({0.2f + 0.1f * static_cast<float>(i), y, 0.0f}, 0.08f, 0.7f);
    }
    return stroke.finish("line");
}

TEST_CASE("Paint undo: two merged strokes undo to before the first and redo to after the second",
          "[paint][undo]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide);
    const uint32_t layer = stack.addLayer("paint");
    const uint32_t other = stack.addLayer("other");
    const test::Snapshot start = test::snapshotOf(stack.layer(layer)->texels);
    std::unique_ptr<PaintStrokeDelta> first = line(stack, layer, *fixture, 0.4f);
    std::unique_ptr<PaintStrokeDelta> second = line(stack, layer, *fixture, 0.5f, PaintBrushKind::Eraser);
    REQUIRE(first);
    REQUIRE(second);
    const test::Snapshot end = test::snapshotOf(stack.layer(layer)->texels);
    std::unique_ptr<PaintStrokeDelta> third = line(stack, other, *fixture, 0.5f);
    CHECK(first->coalescedWith(*third) == nullptr); // another layer: never merged

    std::unique_ptr<Command> merged = first->coalescedWith(*second);
    REQUIRE(merged);
    merged->undo();
    CHECK(test::matches(stack.layer(layer)->texels, start));
    REQUIRE(merged->redo());
    CHECK(test::matches(stack.layer(layer)->texels, end));
    CHECK(merged->byteSize() <= first->byteSize() + second->byteSize());
}

TEST_CASE("Paint undo: the history's memory cap counts every tile a record holds", "[paint][undo]") {
    const auto fixture = makeFixture(makePlane(8), kSide);
    ChannelStack stack(PaintChannel::Diffuse, kSide);
    const uint32_t layer = stack.addLayer("paint");
    std::unique_ptr<PaintStrokeDelta> delta = line(stack, layer, *fixture, 0.5f);
    REQUIRE(delta);
    std::size_t tiles = 0;
    for (const TileChange& change : delta->changes()) {
        tiles += (change.before ? 1 : 0) + (change.after ? 1 : 0);
    }
    CHECK(tiles > 0);
    CHECK(delta->byteSize() >= tiles * kTileTexels * 4); // 8-bit RGBA: 16 KB a tile
    UndoStack history(delta->byteSize() + 1024);
    REQUIRE(history.push(std::move(delta)));
    REQUIRE(history.push(line(stack, layer, *fixture, 0.2f)));
    CHECK(history.totalBytes() <= history.byteBudget() + history.command(history.count() - 1).byteSize());
    CHECK(history.count() == 1); // the older record merged or dropped to fit
}

} // namespace
} // namespace cre::paint
