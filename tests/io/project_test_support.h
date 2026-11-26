#pragma once

// A scene that exercises everything a .cumadh project stores (ADR-020): multires levels with
// sculpted base detail, sculpt layers (opacities positive and negative, hidden, locked),
// freeze masks on the base and a level, two objects (one hidden, one with UVs), a
// material, a light rig, a camera and bookmarks, and paint layers at 8 bits, 16 bits and
// float on three UDIM tiles. Plus bit-for-bit comparisons of what comes back.

#include "../core/undo/undo_test_support.h"
#include "../paint/paint_test_support.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/undo/layer_commands.h"
#include "io/project/project.h"
#include "paint/channel_stack.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <random>
#include <vector>

namespace cumadh::project_test {

using undo_test::requireSameLayers;
using undo_test::requireSameRaw;
using undo_test::sameBits;

// Moves every vertex of `level` (current) by a small pseudo-random offset into `layer`.
inline void sculpt(MultiresMesh& mesh, std::size_t level, uint32_t layer, uint32_t seed, uint32_t every = 1) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> offset(-0.01f, 0.01f);
    const Mesh& m = mesh.level(level);
    std::vector<uint32_t> vertices;
    std::vector<Vec3> positions;
    for (uint32_t v = 0; v < m.vertexCount(); v += every) {
        vertices.push_back(v);
        positions.push_back(m.positions[v] + Vec3{offset(random), offset(random), offset(random)});
    }
    REQUIRE(mesh.setPositions(level, vertices, positions, layer));
}

inline uint32_t addLayer(MultiresMesh& mesh, std::size_t level, std::string name) {
    AddLayerCommand add(mesh, level, std::move(name));
    REQUIRE(add.redo());
    return add.id();
}

inline void setFreeze(MultiresMesh& mesh, std::size_t level, float value, uint32_t every) {
    std::vector<uint32_t> vertices;
    std::vector<float> values;
    for (uint32_t v = 0; v < mesh.level(level).vertexCount(); v += every) {
        vertices.push_back(v);
        values.push_back(value);
    }
    REQUIRE(mesh.setFreeze(level, vertices, values));
}

// The sculpted sphere: three levels, base detail on every level, layers on levels 2
// and 3, freeze on the base and level 2; level 2 active, every level current.
inline MultiresMesh makeSculptedSphere() {
    MultiresMesh mesh(makeQuadSphere(2));
    sculpt(mesh, 0, kBaseDetail, 1);
    for (int i = 0; i < 3; ++i) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
        sculpt(mesh, mesh.activeLevel(), kBaseDetail, 10 + static_cast<uint32_t>(i), 3);
    }
    REQUIRE(mesh.setActiveLevel(2));
    const uint32_t a = addLayer(mesh, 2, "Wrinkles");
    sculpt(mesh, 2, a, 21, 2);
    const uint32_t b = addLayer(mesh, 2, "Pores ✓");
    sculpt(mesh, 2, b, 22, 5);
    {
        auto opacity = LayerPropertyCommand::opacity(mesh, 2, a, -0.35f);
        REQUIRE(opacity->redo());
        auto hidden = LayerPropertyCommand::visible(mesh, 2, b, false);
        REQUIRE(hidden->redo());
    }
    REQUIRE(mesh.updateThrough(3));
    REQUIRE(mesh.setActiveLevel(3));
    const uint32_t c = addLayer(mesh, 3, "Scales");
    sculpt(mesh, 3, c, 31, 7);
    {
        auto opacity = LayerPropertyCommand::opacity(mesh, 3, c, 0.6f);
        REQUIRE(opacity->redo());
        auto locked = LayerPropertyCommand::locked(mesh, 3, c, true);
        REQUIRE(locked->redo());
    }
    // A -0.0 and a subnormal in the base detail must come back as they are.
    {
        std::vector<Vec3>& detail = MultiresUndoAccess::detail(mesh, 3);
        detail[1] = Vec3{-0.0f, std::numeric_limits<float>::denorm_min(), 0.0f};
        const uint32_t touched[] = {1};
        MultiresUndoAccess::refreshFinals(mesh, 3, touched);
    }
    setFreeze(mesh, 0, 1.0f, 4);
    setFreeze(mesh, 2, 0.25f, 3);
    REQUIRE(mesh.setActiveLevel(2));
    REQUIRE(mesh.updateThrough(mesh.highestLevel()));
    return mesh;
}

// Paint at every sample type: Diffuse (RGBA 8-bit sRGB) with two layers on tiles 1001
// and 1002, Normal (RGBA 16-bit) on 1011, Bump (value and alpha, float) on 1001 with a
// -0.0 and a subnormal.
inline std::unique_ptr<paint::PaintDocument> makePaint() {
    using namespace paint;
    auto document = std::make_unique<PaintDocument>();
    std::mt19937 random(7);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const auto fill = [&](ChannelStack& stack, uint32_t layer, int udim, uint32_t tiles) {
        for (uint32_t index = 0; index < tiles; ++index) {
            Tile& tile = stack.layer(layer)->texels.obtain(TileKey{udim, index * 3});
            for (int texel = 0; texel < kTileTexels; texel += 5) {
                tile.store(texel, Rgba{unit(random), unit(random), unit(random), unit(random)});
            }
        }
    };
    ChannelStack* diffuse = document->addChannel(PaintChannel::Diffuse, 512);
    REQUIRE(diffuse != nullptr);
    const uint32_t base = diffuse->addLayer("Base colour");
    const uint32_t dirt = diffuse->addLayer("Dirt");
    fill(*diffuse, base, 1001, 4);
    fill(*diffuse, dirt, 1002, 2);
    REQUIRE(diffuse->setOpacity(dirt, 0.4f));
    REQUIRE(diffuse->setBlendMode(dirt, BlendMode::Multiply));
    REQUIRE(diffuse->setLocked(base, true));
    ChannelStack* normal = document->addChannel(PaintChannel::Normal, 1024);
    REQUIRE(normal != nullptr);
    const uint32_t detail = normal->addLayer("Detail");
    fill(*normal, detail, 1011, 3);
    REQUIRE(normal->setVisible(detail, false));
    ChannelStack* bump = document->addChannel(PaintChannel::Bump, 512);
    REQUIRE(bump != nullptr);
    const uint32_t height = bump->addLayer("Height");
    fill(*bump, height, 1001, 2);
    Tile& tile = bump->layer(height)->texels.obtain(TileKey{1001, 0});
    tile.store(1, Rgba{-0.0f, 0.0f, 0.0f, std::numeric_limits<float>::denorm_min()});
    for (const auto& [channel, stack] : document->channels()) {
        document->channel(channel)->recompositeAll();
    }
    return document;
}

inline Scene makeScene() {
    Scene scene;
    scene.objects.push_back(SceneObject{"Head", makeSculptedSphere(), true});
    Mesh plane = paint::test::makePlane(
        3, [](uint32_t column, Vec3 p) { return Vec2{p.x + static_cast<float>(column % 2), p.y}; });
    scene.objects.push_back(SceneObject{"Ground plane", MultiresMesh(std::move(plane)), false});
    return scene;
}

inline io::ProjectSettings makeSettings() {
    io::ProjectSettings settings;
    Material material = defaultMaterial();
    material.name = "Skin";
    material.channel(MaterialChannel::Diffuse).value = Vec3{0.8f, 0.5f, 0.4f};
    material.channel(MaterialChannel::Normal).texture = "C:/maps/head_normal.<UDIM>.exr";
    settings.materials = {material, std::nullopt};
    LightRig rig = defaultLightRig();
    rig.exposure = 0.75f;
    settings.lights = rig;
    Camera camera;
    camera.focus = Vec3{0.1f, 0.2f, -0.3f};
    camera.yaw = 0.7f;
    camera.pitch = -0.2f;
    camera.distance = 3.3f;
    camera.projection = ProjectionMode::Orthographic;
    settings.camera = camera;
    Camera bookmark = camera;
    bookmark.yaw = -1.25f;
    settings.bookmarks.store(3, bookmark);
    settings.bookmarks.store(9, Camera{});
    return settings;
}

inline bool sameCamera(const Camera& a, const Camera& b) {
    return std::memcmp(&a.focus, &b.focus, sizeof(Vec3)) == 0 &&
           std::memcmp(&a.pivot, &b.pivot, sizeof(Vec3)) == 0 && a.distance == b.distance && a.yaw == b.yaw &&
           a.pitch == b.pitch && a.fieldOfViewY == b.fieldOfViewY && a.nearClip == b.nearClip &&
           a.farClip == b.farClip && a.projection == b.projection;
}

// Same channels, formats, layers (properties and every texel's bits) and composites.
inline void requireSamePaint(const paint::PaintDocument& a, const paint::PaintDocument& b) {
    using namespace paint;
    REQUIRE(a.channels().size() == b.channels().size());
    for (const auto& [channel, sa] : a.channels()) {
        INFO("channel " << paintChannelId(channel));
        const ChannelStack* sb = b.channel(channel);
        REQUIRE(sb != nullptr);
        CHECK(sa.side() == sb->side());
        CHECK(sa.format() == sb->format());
        CHECK(sa.nextLayerId() == sb->nextLayerId());
        REQUIRE(sa.layers().size() == sb->layers().size());
        for (std::size_t i = 0; i < sa.layers().size(); ++i) {
            const PaintLayer& la = sa.layers()[i];
            const PaintLayer& lb = sb->layers()[i];
            CHECK(la.id == lb.id);
            CHECK(la.name == lb.name);
            CHECK(std::memcmp(&la.opacity, &lb.opacity, sizeof(float)) == 0);
            CHECK(la.visible == lb.visible);
            CHECK(la.locked == lb.locked);
            CHECK(la.blend == lb.blend);
            CHECK(la.texels.udims() == lb.texels.udims());
            CHECK(sameContent(la.texels, lb.texels));
            // Tile by tile, by bits (sameContent treats a missing tile as zeros).
            for (const TileKey key : la.texels.keys()) {
                const Tile* ta = la.texels.find(key);
                const Tile* tb = lb.texels.find(key);
                REQUIRE(tb != nullptr);
                if (ta->floatSamples() != nullptr) {
                    REQUIRE(tb->floatSamples() != nullptr);
                    CHECK(sameBits(*ta->floatSamples(), *tb->floatSamples()));
                } else {
                    CHECK(*ta == *tb);
                }
            }
        }
        CHECK(sameContent(sa.composite(), sb->composite()));
    }
}

} // namespace cumadh::project_test
