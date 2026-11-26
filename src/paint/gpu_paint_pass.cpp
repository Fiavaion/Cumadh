#include "paint/gpu_paint_pass.h"

#include "core/math/worker_pool.h"

#include <algorithm>
#include <bit>

namespace cumadh::paint {
namespace {

using namespace gpu_layout;

uint32_t bits(float value) { return std::bit_cast<uint32_t>(value); }

void putVec2(std::vector<uint32_t>& words, uint32_t at, Vec2 v) {
    words[at] = bits(v.x);
    words[at + 1] = bits(v.y);
}

void putVec3(std::vector<uint32_t>& words, uint32_t at, Vec3 v) {
    words[at] = bits(v.x);
    words[at + 1] = bits(v.y);
    words[at + 2] = bits(v.z);
}

void pushVec3(std::vector<uint32_t>& words, Vec3 v) {
    words.push_back(bits(v.x));
    words.push_back(bits(v.y));
    words.push_back(bits(v.z));
}

} // namespace

void packPaintPass(const GpuPassSetup& setup, std::span<const GpuPassDab> dabs, const DabTriangles& triangles,
                   std::span<const GpuPassTile> tiles, const UvCoverage& coverage,
                   std::span<const GpuCloneSource> clone, GpuPaintPass& out, WorkerPool* pool) {
    using namespace gpu_pass;
    out.op = setup.op;
    out.batch = setup.batch;
    out.stamp = setup.stamp;
    out.stencil = setup.stencil;
    const std::span<const TileKey> keys = triangles.tiles();
    out.tileCount = static_cast<uint32_t>(keys.size());
    out.dabCount = static_cast<uint32_t>(dabs.size());
    std::vector<uint32_t>& w = out.words;
    w.assign(kPassHeaderWords, 0);
    const int tilesPerSide = setup.side / kTileSide;

    w[kTileCount] = out.tileCount;
    w[kSide] = static_cast<uint32_t>(setup.side);
    w[kPadding] = static_cast<uint32_t>(std::max(setup.padding, 0));
    w[kColour] = bits(setup.colour.r);
    w[kColour + 1] = bits(setup.colour.g);
    w[kColour + 2] = bits(setup.colour.b);
    w[kColour + 3] = bits(setup.colour.a);
    w[kTilesPerSide] = static_cast<uint32_t>(tilesPerSide);
    putVec2(w, kCloneOffset, setup.cloneOffset);
    w[kStencilOpacity] = bits(setup.stencilFrame.opacity);
    w[kStencilInvert] = setup.stencilFrame.invert ? 1u : 0u;
    w[kStencilTile] = setup.stencilFrame.tile ? 1u : 0u;
    putVec2(w, kStencilCentre, setup.stencilFrame.centre);
    putVec2(w, kStencilAxisU, setup.stencilFrame.axisU);
    putVec2(w, kStencilAxisV, setup.stencilFrame.axisV);
    w[kStencilSize] = static_cast<uint32_t>(setup.stencilWidth);
    w[kStencilSize + 1] = static_cast<uint32_t>(setup.stencilHeight);
    putVec3(w, kEye, setup.eye);
    putVec3(w, kForward, setup.forward);
    putVec3(w, kRight, setup.right);
    putVec3(w, kUp, setup.up);
    w[kOrthographic] = setup.orthographic ? 1u : 0u;
    w[kHalfHeight] = bits(setup.halfHeight);
    putVec2(w, kProjectionCentre, setup.projectionFrame.centre);
    putVec2(w, kProjectionAxisU, setup.projectionFrame.axisU);
    putVec2(w, kProjectionAxisV, setup.projectionFrame.axisV);
    w[kProjectionSize] = static_cast<uint32_t>(setup.projectionWidth);
    w[kProjectionSize + 1] = static_cast<uint32_t>(setup.projectionHeight);
    w[kStampSize] = static_cast<uint32_t>(setup.stampWidth);
    w[kStampSize + 1] = static_cast<uint32_t>(setup.stampHeight);

    // Bins and coverage first, so the tiles can name where theirs are.
    std::vector<uint32_t> bins;
    std::vector<uint32_t> binStart(keys.size());
    std::vector<uint32_t> coverageBlock(keys.size(), kGpuNone);
    std::vector<uint32_t> allCovered(keys.size(), 0);
    std::vector<uint32_t> coverageWords;
    for (std::size_t slot = 0; slot < keys.size(); ++slot) {
        binStart[slot] = static_cast<uint32_t>(bins.size());
        const std::span<const uint32_t> bin = triangles.trianglesOf(slot);
        bins.insert(bins.end(), bin.begin(), bin.end());
        if (const uint64_t* rows = coverage.tileRows(keys[slot].udim, keys[slot].index)) {
            coverageBlock[slot] = static_cast<uint32_t>(coverageWords.size() / kCoverageWords);
            bool full = true;
            for (int row = 0; row < kTileSide; ++row) {
                coverageWords.push_back(static_cast<uint32_t>(rows[row] & 0xFFFFFFFFu));
                coverageWords.push_back(static_cast<uint32_t>(rows[row] >> 32));
                full = full && rows[row] == ~uint64_t{0};
            }
            allCovered[slot] = full ? 1u : 0u;
        }
    }

    w[kTiles] = static_cast<uint32_t>(w.size());
    for (std::size_t slot = 0; slot < keys.size(); ++slot) {
        const TileKey key = keys[slot];
        w.push_back(static_cast<uint32_t>(key.udim));
        w.push_back(key.index);
        w.push_back(static_cast<uint32_t>(static_cast<int>(key.index) % tilesPerSide * kTileSide));
        w.push_back(static_cast<uint32_t>(static_cast<int>(key.index) / tilesPerSide * kTileSide));
        w.push_back(tiles[slot].layerSlot);
        w.push_back(tiles[slot].startSlot);
        w.push_back(tiles[slot].maskSlot);
        w.push_back(binStart[slot]);
        w.push_back(static_cast<uint32_t>(triangles.trianglesOf(slot).size()));
        w.push_back(coverageBlock[slot]);
        w.push_back(allCovered[slot]);
        w.push_back(0);
    }

    w[kTriangles] = static_cast<uint32_t>(w.size());
    {
        // Each triangle's words at a place fixed by its index: the pool may fill them.
        const std::vector<UvTriangle>& all = triangles.triangles();
        const std::size_t first = w.size();
        w.resize(first + all.size() * kTriangleWords);
        const auto fill = [&](std::size_t begin, std::size_t end) {
            for (std::size_t t = begin; t < end; ++t) {
                const UvTriangle& tri = all[t];
                uint32_t* o = w.data() + first + t * kTriangleWords;
                for (int i = 0; i < 3; ++i) {
                    *o++ = bits(tri.t[i].x);
                    *o++ = bits(tri.t[i].y);
                }
                *o++ = bits(tri.area);
                *o++ = static_cast<uint32_t>(tri.udim);
                for (int i = 0; i < 3; ++i) {
                    *o++ = bits(tri.p[i].x);
                    *o++ = bits(tri.p[i].y);
                    *o++ = bits(tri.p[i].z);
                }
                *o++ = bits(tri.normal.x);
                *o++ = bits(tri.normal.y);
                *o++ = bits(tri.normal.z);
            }
        };
        if (pool != nullptr) {
            pool->parallelFor(all.size(), 2048, fill);
        } else {
            fill(0, all.size());
        }
    }

    w[kBins] = static_cast<uint32_t>(w.size());
    w.insert(w.end(), bins.begin(), bins.end());
    w[kCoverage] = static_cast<uint32_t>(w.size());
    w.insert(w.end(), coverageWords.begin(), coverageWords.end());

    w[kDabCount] = out.dabCount;
    w[kDabs] = static_cast<uint32_t>(w.size());
    for (const GpuPassDab& dab : dabs) {
        const std::size_t first = w.size();
        pushVec3(w, dab.centre);
        w.push_back(bits(dab.radius));
        w.push_back(bits(dab.inverseRadius));
        w.push_back(bits(dab.strength));
        pushVec3(w, dab.dryOrigin);
        pushVec3(w, dab.dryNormal);
        w.push_back(bits(dab.dryScale));
        pushVec3(w, dab.stampCentre);
        pushVec3(w, dab.stampAxisU);
        pushVec3(w, dab.stampAxisV);
        w.push_back(bits(dab.stampStrength));
        w.push_back(bits(dab.stampFade));
        w.push_back(dab.stampInvert ? 1u : 0u);
        w.push_back(bits(dab.halfWidth));
        w.push_back(bits(dab.size.x));
        w.push_back(bits(dab.size.y));
        w.resize(first + kDabWords, 0);
    }

    w[kFalloff] = static_cast<uint32_t>(w.size());
    for (const float value : setup.falloff->values) {
        w.push_back(bits(value));
    }

    w[kCloneTable] = static_cast<uint32_t>(w.size());
    w[kCloneCount] = static_cast<uint32_t>(clone.size());
    for (const GpuCloneSource& source : clone) {
        w.push_back(static_cast<uint32_t>(source.key.udim));
        w.push_back(source.key.index);
        w.push_back(source.slot);
    }
}

} // namespace cumadh::paint
