#pragma once

// Helpers for the paint tests: UV-mapped planes with their BVH and UV coverage, a camera
// looking at them, direct texel access and whole-layer snapshots.

#include "core/bvh/base_bvh.h"
#include "core/bvh/level_bvh.h"
#include "core/mesh/mesh.h"
#include "core/scene/camera.h"
#include "paint/channel_stack.h"
#include "paint/uv_coverage.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace cumadh::paint::test {

// The UV of a quad corner: the quad's column (0 .. n - 1) and the corner's position.
using UvOf = std::function<Vec2(uint32_t column, Vec3 position)>;

// An n x n grid of quads on z = height(x, y) over [0, 1]^2, wound to face +z, with UVs
// from `uvOf` (by default the identity: UV (x, y), all in UDIM tile 1001).
inline Mesh makePlane(uint32_t n, const UvOf& uvOf = {},
                      const std::function<float(float, float)>& height = {}) {
    Mesh mesh;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            const float x = static_cast<float>(i) / static_cast<float>(n);
            const float y = static_cast<float>(j) / static_cast<float>(n);
            mesh.positions.push_back({x, y, height ? height(x, y) : 0.0f});
        }
    }
    const auto index = [n](uint32_t i, uint32_t j) { return j * (n + 1) + i; };
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t corners[4] = {index(i, j), index(i + 1, j), index(i + 1, j + 1), index(i, j + 1)};
            mesh.addFace({corners[0], corners[1], corners[2], corners[3]});
            for (const uint32_t v : corners) {
                const Vec3 p = mesh.positions[v];
                mesh.uvs.push_back(uvOf ? uvOf(i, p) : Vec2{p.x, p.y});
            }
        }
    }
    return mesh;
}

// The mesh with what a paint stroke needs beside it.
struct PaintFixture {
    Mesh mesh;
    std::shared_ptr<const BaseBvh> base;
    std::shared_ptr<LevelBvh> bvh;
    UvCoverage coverage;
};

inline std::unique_ptr<PaintFixture> makeFixture(Mesh mesh, int side) {
    auto fixture = std::make_unique<PaintFixture>();
    fixture->mesh = std::move(mesh);
    fixture->base = std::make_shared<const BaseBvh>(fixture->mesh);
    fixture->bvh = LevelBvh::build(fixture->base, fixture->mesh, fixture->mesh, 0);
    fixture->coverage = UvCoverage::build(fixture->mesh, side);
    return fixture;
}

// A perspective camera on the +z side looking at the plane's centre.
inline Camera planeCamera() {
    Camera camera;
    camera.focus = {0.5f, 0.5f, 0.0f};
    camera.pivot = camera.focus;
    camera.distance = 2.0f;
    return camera;
}

// A float RGBA linear format: weights and colours read back without quantising.
inline TextureFormat floatRgba() { return {PixelType::Float32, 4, ColorSpace::Linear}; }

// Texel (x, y) of UDIM tile 1001 of a layer.
inline Rgba texelOf(const ChannelStack& stack, uint32_t layer, int x, int y, int udim = 1001) {
    return stack.layer(layer)->texels.texel(udim, x, y);
}

// Every tile of a texture, copied: a snapshot to compare against later.
using Snapshot = std::map<TileKey, Tile>;

inline Snapshot snapshotOf(const TiledTexture& texture) {
    Snapshot out;
    for (const TileKey& key : texture.keys()) {
        out.emplace(key, *texture.find(key));
    }
    return out;
}

// Whether `texture` holds exactly the content of `snapshot` (missing = all zero).
inline bool matches(const TiledTexture& texture, const Snapshot& snapshot) {
    for (const TileKey& key : texture.keys()) {
        const auto it = snapshot.find(key);
        if (!sameContent(texture.find(key), it == snapshot.end() ? nullptr : &it->second)) {
            return false;
        }
    }
    for (const auto& [key, tile] : snapshot) {
        if (!sameContent(texture.find(key), &tile)) {
            return false;
        }
    }
    return true;
}

// Whether the stack's composite equals a recomposition of every tile from the layers.
inline bool compositeIsFull(const ChannelStack& stack) {
    std::vector<TileKey> keys = stack.composite().keys();
    for (const PaintLayer& layer : stack.layers()) {
        const std::vector<TileKey> more = layer.texels.keys();
        keys.insert(keys.end(), more.begin(), more.end());
    }
    for (const TileKey& key : keys) {
        Tile expected(stack.format());
        const bool any = compositeTile(stack, key, expected);
        const Tile* actual = stack.composite().find(key);
        if (any ? (actual == nullptr || !(*actual == expected)) : actual != nullptr) {
            return false;
        }
    }
    return true;
}

} // namespace cumadh::paint::test
