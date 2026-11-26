#pragma once

// What a paint stroke is asked to do (MUDBOX_PARITY §9 "Tools: Paint Brush, Projection,
// Airbrush, ..., Paint Erase, Clone, Dry Brush"; PRD M4 "paint uses same stroke
// pipeline and falloff curves"; ADR-019).
//
// The shared brush parameters are a sculpt BrushPreset (size in screen pixels,
// strength, falloff, spacing, steady stroke, pressure curves, stamp, stencil options):
// §4 "Falloff applies identically to sculpt and paint tools". Strength is the brush's
// opacity for every capped brush and its flow for the Airbrush (paint_stroke.h).

#include "core/math/vec.h"
#include "paint/projection_image.h"
#include "paint/texture_format.h"
#include "sculpt/alpha_image.h"
#include "sculpt/brush_preset.h"
#include "sculpt/dab_alpha.h"
#include "sculpt/stencil.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace cumadh::paint {

enum class PaintBrushKind : uint8_t {
    Paint,      // §9 Paint Brush: colour, capped at the stroke's opacity
    Airbrush,   // §9 Airbrush: colour, built up dab by dab at the flow
    DryBrush,   // §9 Dry Brush: colour on raised areas only
    Clone,      // §9 Clone: colour copied from an offset in UV space
    Projection, // §9 Projection: a screen-space image projected onto the surface
    Eraser,     // §9 Paint Erase: removes the layer's paint (its alpha)
};

// "paint", "airbrush", "dryBrush", "clone", "projection", "eraser".
std::string_view paintBrushId(PaintBrushKind kind);
std::optional<PaintBrushKind> paintBrushFromId(std::string_view id);
// "Paint Brush", "Airbrush", "Dry Brush", "Clone", "Projection", "Paint Erase".
std::string_view paintBrushName(PaintBrushKind kind);

// A brush's defaults: the sculpt preset defaults (falloff "smooth", spacing 0.1,
// Strength on Pressure) with the brush's name, Size 20 and Strength 100, the Airbrush
// Strength (flow) 25. MUDBOX_PARITY gives no numbers for the paint tools; these are
// Cumadh's own until a side-by-side check (docs/STATUS.md).
sculpt::BrushPreset defaultPaintPreset(PaintBrushKind kind);

struct PaintSettings {
    PaintBrushKind brush = PaintBrushKind::Paint;
    sculpt::BrushPreset preset = defaultPaintPreset(PaintBrushKind::Paint);
    // §9 colour picker: the brush colour, linear (the colour picker converts from sRGB).
    // Its alpha is not used: coverage comes from the dab's weight.
    Rgba colour{1.0f, 1.0f, 1.0f, 1.0f};
    // Dry Brush: the height above the dab's average plane, as a fraction of the dab's
    // radius, over which paint goes from none (at the plane) to full (dry_brush_op.h).
    float dryDepth = 0.1f;
    // Clone: where the colour comes from, as an offset in UV units from each painted
    // texel (clone_op.h).
    Vec2 cloneOffset;
    // Projection: the image and where it lies on screen, placed as a stencil is
    // (sculpt/stencil.h; MUDBOX_PARITY §9 "image stamp with screen-space projection").
    std::shared_ptr<const ProjectionImage> projection;
    sculpt::StencilPlacement projectionPlacement;
    // §5 stamps (with preset.stamp) and the viewport's stencil, as for sculpting.
    std::shared_ptr<const sculpt::AlphaImage> stampImage;
    sculpt::StrokeStencil stencil;
    // Seam padding in texels: how far beyond a UV island's border a dab still paints
    // (uv_coverage.h). 0 turns dilation off. The app gives seamPaddingFor(side).
    int padding = 2;
};

// The seam padding for a channel of `side` texels: side / 256, at least 2 and at most 16
// (2 at 512, 4 at 1 k, 8 at 2 k, 16 at 4 k and 8 k). The viewport samples a 4 k texture
// at mip levels 1 to 3 at usual zooms, and each level halves the padding: 2 texels left a
// chart's edge 10-40 % unpainted from mip 1 up, a light hairline along every UV seam
// through the paint (QA 2026-10, the tutorial head). 16 keeps the edge painted to LOD 3.5;
// the cap bounds the gutter work per dab at 8 k (PRD M4 paint latency).
inline int seamPaddingFor(int side) { return std::clamp(side / 256, 2, 16); }

} // namespace cumadh::paint
