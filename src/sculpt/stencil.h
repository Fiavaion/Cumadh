#pragma once

// Stencils (MUDBOX_PARITY §5 "Stencils (screen-projected)"): one greyscale image laid
// over the viewport, which modulates any sculpt or paint tool by its value at each
// vertex's projected screen position.
//
// Placement (StencilPlacement), in screen pixels with y down as PointerSample:
//   - the image's centre lies at `centre`;
//   - `scale` screen pixels per image pixel;
//   - `angle` degrees, clockwise as seen on screen. The image's x axis runs along
//     X = (cos a, sin a) on screen and its y axis (downwards in the image) along
//     Y = (-sin a, cos a), so at angle 0 the image is shown upright and unrotated.
// A screen point s maps to image pixel coordinates
//     ix = (s - centre).X / scale + width / 2,  iy = (s - centre).Y / scale + height / 2
// and to uv = (ix / width, iy / height) for AlphaImage's sampling.
//
// The weight (stencilWeight), in [0, 1]:
//     v = image(uv): sampleTiled if `tile` (§5 Tile), else sampleClamped (0 outside
//         the image, as if it were surrounded by black);
//     v = 1 - v if `invert` (§5 Invert);
//     w = 1 - opacity x (1 - v) (§5 Opacity slider): opacity 1 applies the stencil
//         fully, 0 turns it off (w = 1 everywhere).
//
// Transform drags (§5 and §8: S+LMB move, S+MMB rotate, S+RMB scale; the hotkeys
// themselves are the app's): dragStencil turns one pointer delta in screen pixels into
// a new placement. Deltas compose: applying a drag in several pieces gives the same
// placement (up to rounding, and while the scale
// stays within its limits) as applying their sum at once, so the app can call it on
// every mouse move.

#include "core/json/json.h"
#include "core/math/vec.h"
#include "sculpt/alpha_image.h"

#include <cstdint>
#include <string>

namespace cumadh::sculpt {

struct StencilPlacement {
    Vec2 centre;
    float angle = 0.0f; // degrees, clockwise on screen, kept in (-180, 180]
    float scale = 1.0f; // screen pixels per image pixel, [kMinScale, kMaxScale]

    static constexpr float kMinScale = 0.01f;
    static constexpr float kMaxScale = 100.0f;

    friend bool operator==(const StencilPlacement&, const StencilPlacement&) = default;
};

// What a brush stores about the stencil (brush_preset.h). The placement is view state,
// not part of a brush: it stays with the viewport when the brush changes.
struct StencilOptions {
    // Whether the brush is modulated by the active stencil.
    bool enabled = false;
    // The stencil's name in the stencil library (alpha_library.h); empty for none.
    std::string image;
    // §5 Opacity slider, [0, 1].
    float opacity = 1.0f;
    // §5 Invert.
    bool invert = false;
    // §5 Tile: repeat the image across the whole viewport.
    bool tile = false;
    // §5's "Lock to camera option" is not here: the spec names it without saying what
    // it does, so it is left for the user to define (docs/STATUS.md, M3 §5). Preset files
    // written while it was stored keep loading: readStencilOptions ignores
    // "lockToCamera" like any member it does not know.

    friend bool operator==(const StencilOptions&, const StencilOptions&) = default;
};

json::Value toJson(const StencilOptions& options);
// Reads the members present in `object` into `options` (absent ones keep their value).
bool readStencilOptions(const json::Value& object, StencilOptions& options, std::string& error);

// §5/§8 stencil transform drags.
enum class StencilDrag : uint8_t {
    Move,   // S+LMB: the stencil follows the pointer
    Rotate, // S+MMB: dragging right turns it clockwise, kDegreesPerPixel per pixel
    Scale   // S+RMB: dragging right enlarges it, doubling every kPixelsPerDoubling pixels
};
inline constexpr float kStencilDegreesPerPixel = 0.5f;
inline constexpr float kStencilPixelsPerDoubling = 200.0f;

// The placement after dragging by `delta` screen pixels in `mode`. Rotate and Scale use
// the horizontal component only and keep the centre where it is; the scale is held to
// [kMinScale, kMaxScale].
StencilPlacement dragStencil(const StencilPlacement& placement, StencilDrag mode, Vec2 delta);

// The placement that shows a width x height image whole and as large as possible,
// centred in a viewport of `viewport` pixels, unrotated.
StencilPlacement fitStencil(int width, int height, Vec2 viewport);

// Where image pixel coordinates (ix, iy) of a width x height image lie on screen: the
// inverse of the mapping above, for drawing the stencil's outline.
Vec2 stencilImageToScreen(const StencilPlacement& placement, int width, int height, Vec2 imagePoint);

// The stencil prepared for per-vertex lookups.
struct StencilFrame {
    const AlphaImage* image = nullptr; // not owned; must outlive the frame
    Vec2 centre;
    Vec2 axisU; // X / (scale x width): u = 0.5 + (s - centre).axisU
    Vec2 axisV; // Y / (scale x height)
    float opacity = 1.0f;
    bool invert = false;
    bool tile = false;
};

StencilFrame makeStencilFrame(const StencilOptions& options, const StencilPlacement& placement,
                              const AlphaImage& image);
// The same mapping for a width x height image that is not an AlphaImage (the paint
// Projection brush's colour image, paint/ops/projection_op.h); `image` stays null, so
// stencilWeight may not be called with it, only stencilUv.
StencilFrame makeStencilFrame(const StencilOptions& options, const StencilPlacement& placement, int width,
                              int height);

// The image uv at screen position `screen` (the mapping at the top of this file).
Vec2 stencilUv(const StencilFrame& frame, Vec2 screen);

// The stencil's weight at screen position `screen`, in [0, 1]. No allocation.
float stencilWeight(const StencilFrame& frame, Vec2 screen);

} // namespace cumadh::sculpt
