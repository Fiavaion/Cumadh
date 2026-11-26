// The paint layer commands (paint/paint_layer_commands.h; MUDBOX_PARITY §7 paint layers):
// every command's undo restores the stack bit for bit (ids, order, properties, texels and
// composite), its redo gives back exactly the state it made, and Merge Down equals the
// composite of the two layers it merges.

#include "paint/paint_layer_commands.h"

#include "paint_test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace cumadh;
using namespace cumadh::paint;

namespace {

struct LayerState {
    uint32_t id;
    PaintLayerProperties properties;
    std::vector<TileKey> keys;
};

// Everything the commands may change: the layers in order with their properties and
// texels (as a list of tiles, compared by content below), and the composite.
struct StackState {
    std::vector<LayerState> layers;
    uint32_t nextId = 0;
};

StackState stateOf(const ChannelStack& stack) {
    StackState state;
    for (const PaintLayer& layer : stack.layers()) {
        state.layers.push_back({layer.id, propertiesOf(layer), layer.texels.keys()});
    }
    state.nextId = stack.nextLayerId();
    return state;
}

// Copies of every layer's texels and of the composite, for a bit-for-bit comparison.
struct Snapshot {
    StackState state;
    std::vector<std::unique_ptr<TiledTexture>> texels;
    std::unique_ptr<TiledTexture> composite;
};

std::unique_ptr<TiledTexture> copyTexture(const TiledTexture& source) {
    auto copy = std::make_unique<TiledTexture>(source.format(), source.side());
    for (const TileKey& key : source.keys()) {
        copy->put(key, source.find(key));
    }
    return copy;
}

Snapshot snapshot(ChannelStack& stack) {
    stack.updateComposite(); // what the app's flush does after every command
    Snapshot s{stateOf(stack), {}, copyTexture(stack.composite())};
    for (const PaintLayer& layer : stack.layers()) {
        s.texels.push_back(copyTexture(layer.texels));
    }
    return s;
}

void checkSame(ChannelStack& stack, const Snapshot& expected) {
    const Snapshot now = snapshot(stack);
    REQUIRE(now.state.layers.size() == expected.state.layers.size());
    for (std::size_t i = 0; i < now.state.layers.size(); ++i) {
        CHECK(now.state.layers[i].id == expected.state.layers[i].id);
        CHECK(now.state.layers[i].properties == expected.state.layers[i].properties);
        CHECK(sameContent(*now.texels[i], *expected.texels[i]));
    }
    CHECK(sameContent(*now.composite, *expected.composite));
}

// Three layers of random paint over overlapping tiles, with mixed blend modes.
void paintLayers(ChannelStack& stack) {
    uint32_t state = 12345u;
    const auto next = [&state] {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / 16777216.0f;
    };
    const BlendMode blends[3] = {BlendMode::Normal, BlendMode::Multiply, BlendMode::Screen};
    for (int l = 0; l < 3; ++l) {
        const uint32_t id = stack.addLayer("layer " + std::to_string(l));
        stack.setBlendMode(id, blends[l]);
        stack.setOpacity(id, 0.5f + 0.25f * static_cast<float>(l));
        PaintLayer& layer = *stack.layer(id);
        for (uint32_t index = static_cast<uint32_t>(l); index < static_cast<uint32_t>(l) + 3; ++index) {
            Tile& tile = layer.texels.obtain({kFirstUdim, index});
            for (int texel = 0; texel < kTileTexels; texel += 7) {
                tile.store(texel, {next(), next(), next(), next()});
            }
            stack.markDirty({kFirstUdim, index});
        }
    }
}

} // namespace

TEST_CASE("Paint layer commands undo bit-exactly and redo what they did", "[paint][layers][undo]") {
    // Mutants: Delete's undo inserts at the top instead of the old index; Merge's undo
    // leaves the lower layer's tiles merged; Duplicate's redo after undo takes a new id;
    // a property command's undo forgets the blend mode.
    struct Case {
        const char* name;
        std::function<std::unique_ptr<Command>(ChannelStack&)> make;
        // What the applied command must show (empty: nothing more than a changed stack).
        std::function<bool(const ChannelStack&)> applied = nullptr;
    };
    const auto id = [](const ChannelStack& stack, std::size_t index) { return stack.layers()[index].id; };
    const Case cases[] = {
        {"add", [](ChannelStack& s) { return std::make_unique<AddPaintLayer>(s, "new"); }},
        {"delete middle", [&](ChannelStack& s) { return std::make_unique<DeletePaintLayer>(s, id(s, 1)); }},
        {"duplicate bottom",
         [&](ChannelStack& s) { return std::make_unique<DuplicatePaintLayer>(s, id(s, 0)); }},
        {"merge top down",
         [&](ChannelStack& s) { return std::make_unique<MergePaintLayerDown>(s, id(s, 2)); }},
        {"move bottom up",
         [&](ChannelStack& s) { return std::make_unique<MovePaintLayer>(s, id(s, 0), true); }},
        {"move top down",
         [&](ChannelStack& s) { return std::make_unique<MovePaintLayer>(s, id(s, 2), false); }},
        {"properties",
         [&](ChannelStack& s) {
             PaintLayerProperties p = propertiesOf(s.layers()[1]);
             p.opacity = 0.2f;
             p.visible = false;
             p.locked = true;
             p.blend = BlendMode::Difference;
             p.name = "renamed";
             return std::make_unique<SetPaintLayerProperties>(s, id(s, 1), p, "Paint layer properties");
         },
         [](const ChannelStack& s) {
             const PaintLayer& l = s.layers()[1];
             return l.opacity == 0.2f && !l.visible && l.locked && l.blend == BlendMode::Difference &&
                    l.name == "renamed";
         }},
    };
    for (const Case& c : cases) {
        DYNAMIC_SECTION(c.name) {
            ChannelStack stack(PaintChannel::Diffuse, 512);
            paintLayers(stack);
            const Snapshot before = snapshot(stack);
            std::unique_ptr<Command> command = c.make(stack);
            REQUIRE(command->redo());
            const Snapshot after = snapshot(stack);
            CHECK(command->byteSize() > 0);
            if (c.applied) {
                CHECK(c.applied(stack));
            }
            command->undo();
            checkSame(stack, before);
            REQUIRE(command->redo());
            checkSame(stack, after);
            command->undo();
            checkSame(stack, before);
        }
    }
}

TEST_CASE("Merge Down gives the composite of the two layers", "[paint][layers]") {
    // Normal layers: source-over is associative, so merging the top layer into a Normal
    // layer at full opacity leaves the composite as it was (to float rounding).
    ChannelStack stack(PaintChannel::Diffuse, 512, test::floatRgba());
    paintLayers(stack);
    for (const uint32_t id : {stack.layers()[1].id, stack.layers()[2].id}) {
        stack.setBlendMode(id, BlendMode::Normal);
    }
    stack.setOpacity(stack.layers()[1].id, 1.0f);
    stack.updateComposite();
    const std::unique_ptr<TiledTexture> composite = copyTexture(stack.composite());
    MergePaintLayerDown merge(stack, stack.layers()[2].id);
    REQUIRE(merge.redo());
    CHECK(stack.layers().size() == 2);
    stack.updateComposite();
    REQUIRE(stack.composite().keys() == composite->keys());
    float worst = 0.0f;
    for (const TileKey& key : composite->keys()) {
        for (int texel = 0; texel < kTileTexels; ++texel) {
            const Rgba a = stack.composite().find(key)->load(texel);
            const Rgba b = composite->find(key)->load(texel);
            for (const float d : {a.r - b.r, a.g - b.g, a.b - b.b, a.a - b.a}) {
                worst = std::max(worst, std::abs(d));
            }
        }
    }
    CHECK(worst < 1e-5f);
    // Nothing below the bottom layer: refused, nothing changed.
    MergePaintLayerDown bottom(stack, stack.layers()[0].id);
    CHECK_FALSE(bottom.redo());
    CHECK(stack.layers().size() == 2);
}
