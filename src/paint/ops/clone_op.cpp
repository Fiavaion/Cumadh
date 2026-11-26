#include "paint/ops/clone_op.h"

#include "paint/uv_raster.h"

#include <algorithm>
#include <cmath>

namespace cumadh::paint {
namespace {

Rgba lerp(const Rgba& a, const Rgba& b, float t) {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

} // namespace

void CloneOp::cache(TileKey key, const StrokeStartTiles& start) {
    if (m_sources.count(key) != 0) {
        return;
    }
    const Tile* tile = start.tileAtStrokeStart(key);
    m_sources.emplace(key, tile != nullptr ? std::make_shared<const Tile>(*tile) : nullptr);
}

void cloneSourceKeys(std::span<const TileKey> tiles, Vec2 offset, int side, std::vector<TileKey>& out) {
    const int tilesPerSide = side / kTileSide;
    const float margin = 1.0f / static_cast<float>(side); // the bilinear neighbours
    for (const TileKey& key : tiles) {
        const int tx = static_cast<int>(key.index) % tilesPerSide;
        const int ty = static_cast<int>(key.index) / tilesPerSide;
        // The tile's UV rectangle moved by the offset (texel space y runs down, v up).
        const Vec2 topLeft =
            toUv({static_cast<float>(tx * kTileSide), static_cast<float>(ty * kTileSide)}, key.udim, side);
        const Vec2 bottomRight =
            toUv({static_cast<float>((tx + 1) * kTileSide), static_cast<float>((ty + 1) * kTileSide)},
                 key.udim, side);
        const float u0 = topLeft.x + offset.x - margin;
        const float u1 = bottomRight.x + offset.x + margin;
        const float v0 = bottomRight.y + offset.y - margin;
        const float v1 = topLeft.y + offset.y + margin;
        for (int cv = static_cast<int>(std::floor(v0)); cv <= static_cast<int>(std::floor(v1)); ++cv) {
            for (int cu = static_cast<int>(std::floor(u0)); cu <= static_cast<int>(std::floor(u1)); ++cu) {
                const int udim = udimTile(cu, cv).value_or(0);
                if (udim == 0) {
                    continue;
                }
                const Vec2 a = toTexelSpace(
                    {std::max(u0, static_cast<float>(cu)), std::min(v1, static_cast<float>(cv + 1))}, udim,
                    side);
                const Vec2 b = toTexelSpace(
                    {std::min(u1, static_cast<float>(cu + 1)), std::max(v0, static_cast<float>(cv))}, udim,
                    side);
                const int x0 = std::clamp(static_cast<int>(std::floor(a.x)) / kTileSide, 0, tilesPerSide - 1);
                const int x1 = std::clamp(static_cast<int>(std::floor(b.x)) / kTileSide, 0, tilesPerSide - 1);
                const int y0 = std::clamp(static_cast<int>(std::floor(a.y)) / kTileSide, 0, tilesPerSide - 1);
                const int y1 = std::clamp(static_cast<int>(std::floor(b.y)) / kTileSide, 0, tilesPerSide - 1);
                for (int y = y0; y <= y1; ++y) {
                    for (int x = x0; x <= x1; ++x) {
                        out.push_back({udim, static_cast<uint32_t>(y * tilesPerSide + x)});
                    }
                }
            }
        }
    }
}

void CloneOp::prepareDab(const PaintDab& /*dab*/, std::span<const TileKey> tiles,
                         const StrokeStartTiles& start) {
    m_tilesPerSide = start.texture().tilesPerSide();
    m_keys.clear();
    cloneSourceKeys(tiles, m_offset, m_side, m_keys);
    for (const TileKey& key : m_keys) {
        cache(key, start);
    }
}

Rgba CloneOp::fetch(int udim, int x, int y) const {
    const TileKey key{udim, static_cast<uint32_t>((y / kTileSide) * m_tilesPerSide + x / kTileSide)};
    const auto it = m_sources.find(key);
    if (it == m_sources.end() || !it->second) {
        return {};
    }
    return it->second->load((y % kTileSide) * kTileSide + x % kTileSide);
}

Rgba CloneOp::source(const TexelPoint& texel) const {
    const Vec2 uv = texel.uv + m_offset;
    const int udim = udimOf(uv);
    if (udim == 0) {
        return {};
    }
    const Vec2 t = toTexelSpace(uv, udim, m_side);
    const float limit = static_cast<float>(m_side - 1);
    // A position within a thousandth of a texel of a centre is that centre: the UV
    // round trip of a whole-texel offset is off by float rounding, not by intent.
    const auto snap = [](float f) {
        const float nearest = std::round(f);
        return std::fabs(f - nearest) < 1e-3f ? nearest : f;
    };
    const float fx = std::clamp(snap(t.x - 0.5f), 0.0f, limit);
    const float fy = std::clamp(snap(t.y - 0.5f), 0.0f, limit);
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const int x1 = std::min(x0 + 1, m_side - 1);
    const int y1 = std::min(y0 + 1, m_side - 1);
    const float wx = fx - static_cast<float>(x0);
    const float wy = fy - static_cast<float>(y0);
    // Whole-texel offsets land on texel centres: take the texel itself, bit for bit.
    if (wx == 0.0f && wy == 0.0f) {
        return fetch(udim, x0, y0);
    }
    return lerp(lerp(fetch(udim, x0, y0), fetch(udim, x1, y0), wx),
                lerp(fetch(udim, x0, y1), fetch(udim, x1, y1), wx), wy);
}

} // namespace cumadh::paint
