#pragma once

// One GPU paint pass packed into words (ARCHITECTURE ADR-023 (b)): what shaders/
// paint_dab.comp reads. The numbers below are repeated there; change both together.
//
// A pass is one dispatch, one workgroup per 64 x 64 tile. Its words are a header of
// gpu_layout::kPassHeaderWords, then the arrays the header points to (offsets relative to
// the header's first word):
//   tiles      kTileWords each: UDIM, tile index, origin x, y in the UDIM tile, the layer's
//              slot, the stroke-start slot (kGpuNone: the tile was empty), the mask slot
//              (kGpuNone: the op accumulates), the first and count of its bins, its
//              coverage block (kGpuNone: the layout does not touch its UDIM tile), and
//              whether the layout covers it whole (no seam padding to do);
//   triangles  kTriangleWords each: texel-space corners (6), area, UDIM, world corners
//              (9), unit normal (3): DabTriangles' UvTriangle;
//   bins       triangle indices per tile, in DabTriangles::trianglesOf order;
//   coverage   kCoverageWords per tile with a coverage block: UvCoverage's 64 rows;
//   dabs       kDabWords each (GpuPassDab);
//   falloff    the 256 values of the stroke's FalloffLut;
//   clone      kCloneEntryWords each: UDIM, tile index, slot (kGpuNone: empty), sorted.
// Floats are stored as their bits.

#include "core/math/vec.h"
#include "paint/dab_texels.h"
#include "paint/gpu_work.h"
#include "paint/texture_format.h"
#include "paint/uv_coverage.h"
#include "sculpt/falloff_curve.h"
#include "sculpt/stencil.h"

#include <cstdint>
#include <span>

namespace cumadh {
class WorkerPool;
}

namespace cumadh::paint {

namespace gpu_pass {
inline constexpr uint32_t kTileCount = 0;
inline constexpr uint32_t kTiles = 1;
inline constexpr uint32_t kTriangles = 2;
inline constexpr uint32_t kBins = 3;
inline constexpr uint32_t kCoverage = 4;
inline constexpr uint32_t kDabCount = 5;
inline constexpr uint32_t kDabs = 6;
inline constexpr uint32_t kFalloff = 7;
inline constexpr uint32_t kSide = 8;
inline constexpr uint32_t kPadding = 9;
inline constexpr uint32_t kColour = 10; // 4
inline constexpr uint32_t kTilesPerSide = 14;
inline constexpr uint32_t kCloneTable = 15;
inline constexpr uint32_t kCloneCount = 16;
inline constexpr uint32_t kCloneOffset = 17; // 2
inline constexpr uint32_t kStencilOpacity = 19;
inline constexpr uint32_t kStencilInvert = 20;
inline constexpr uint32_t kStencilTile = 21;
inline constexpr uint32_t kStencilCentre = 22; // 2
inline constexpr uint32_t kStencilAxisU = 24;  // 2
inline constexpr uint32_t kStencilAxisV = 26;  // 2
inline constexpr uint32_t kStencilSize = 28;   // 2: width, height
inline constexpr uint32_t kEye = 30;           // 3
inline constexpr uint32_t kForward = 33;       // 3
inline constexpr uint32_t kRight = 36;         // 3
inline constexpr uint32_t kUp = 39;            // 3
inline constexpr uint32_t kOrthographic = 42;
inline constexpr uint32_t kHalfHeight = 43;
inline constexpr uint32_t kProjectionCentre = 44; // 2
inline constexpr uint32_t kProjectionAxisU = 46;  // 2
inline constexpr uint32_t kProjectionAxisV = 48;  // 2
inline constexpr uint32_t kProjectionSize = 50;   // 2
inline constexpr uint32_t kStampSize = 52;        // 2
} // namespace gpu_pass

// One dab as the shader takes it.
struct GpuPassDab {
    Vec3 centre;
    float radius = 0.0f;
    float inverseRadius = 0.0f;
    float strength = 0.0f;
    // The Dry Brush's plane (dry_brush_op.h): origin, unit normal, 1 / (depth x radius) or 0.
    Vec3 dryOrigin;
    Vec3 dryNormal;
    float dryScale = 0.0f;
    // The stamp's placement (sculpt/stamp.h StampDabFrame).
    Vec3 stampCentre;
    Vec3 stampAxisU;
    Vec3 stampAxisV;
    float stampStrength = 1.0f;
    float stampFade = 0.0f;
    bool stampInvert = false;
    // The pixel projection's viewport-dependent numbers (core/scene/navigation.h
    // PixelProjection: half width, viewport size), for the stencil and Projection.
    float halfWidth = 1.0f;
    Vec2 size{1.0f, 1.0f};
};

// What a pass's tile slot names (one per DabTriangles tile, in its order).
struct GpuPassTile {
    uint32_t layerSlot = kGpuNone;
    uint32_t startSlot = kGpuNone;
    uint32_t maskSlot = kGpuNone;
};

struct GpuCloneSource {
    TileKey key;
    uint32_t slot = kGpuNone;
};

// The pass-wide settings.
struct GpuPassSetup {
    GpuOp op = GpuOp::Paint;
    bool batch = false;
    bool stamp = false;
    bool stencil = false;
    int side = 0;
    int padding = 0;
    Rgba colour;
    Vec2 cloneOffset;
    const sculpt::FalloffLut* falloff = nullptr;
    // The stencil (sculpt/stencil.h StencilFrame without its image pointer) and its image size.
    sculpt::StencilFrame stencilFrame;
    int stencilWidth = 0;
    int stencilHeight = 0;
    // The camera's half of PixelProjection.
    Vec3 eye;
    Vec3 forward;
    Vec3 right;
    Vec3 up;
    bool orthographic = false;
    float halfHeight = 1.0f;
    // Projection: the image's placement and size.
    sculpt::StencilFrame projectionFrame;
    int projectionWidth = 0;
    int projectionHeight = 0;
    int stampWidth = 0;
    int stampHeight = 0;
};

// Packs a pass over `triangles`' tiles (each with `tiles[i]`'s slots); `clone` must be sorted
// by key and unique. The op, flags and counts go into `out` too. `pool` (may be null) packs
// the triangles; the words are the same without it.
void packPaintPass(const GpuPassSetup& setup, std::span<const GpuPassDab> dabs, const DabTriangles& triangles,
                   std::span<const GpuPassTile> tiles, const UvCoverage& coverage,
                   std::span<const GpuCloneSource> clone, GpuPaintPass& out, WorkerPool* pool = nullptr);

} // namespace cumadh::paint
