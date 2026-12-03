#pragma once

// The brush thumbnails' camera and renderer (UI overhaul S4: a picture of what each brush
// does for the tool tiles of the Sculpt Tools and Paint Tools trays, MUDBOX_PARITY §3 and
// §9). A small CPU rasteriser, not the viewport's Vulkan renderer: the thumbnails are
// regenerated and checked by ctest on machines without a GPU, and must come out the same
// on every one of them.
//
// One camera serves the stroke and the picture: orthographic, 40 degrees above the patch,
// looking along -Z at a square patch in the XZ plane (+Y up), framed so the surface fills
// the view. The stroke's pointer samples are pixels of a kViewportSide square viewport, and
// the picture is rasterised at that size (4 x 4 samples per output pixel), shaded with a
// key, a fill and a rim light from the interpolated vertex normals, averaged down to
// kThumbnailSide and cut to a rounded square whose corners are transparent, so the tile
// sits on either theme's background.

#include "core/image/image.h"
#include "core/math/vec.h"
#include "core/mesh/mesh.h"
#include "core/scene/camera.h"

#include <span>

namespace cumadh::paint {
class TiledTexture;
}

namespace cumadh::thumbnails {

inline constexpr int kThumbnailSide = 128; // the PNG (the app shows it at 48-64 logical px)
inline constexpr int kSupersample = 4;     // samples per output pixel, along each axis
inline constexpr int kViewportSide = kThumbnailSide * kSupersample;

// The camera every thumbnail's stroke is drawn through and rendered from.
Camera thumbnailCamera();
inline Vec2 thumbnailViewport() {
    return {static_cast<float>(kViewportSide), static_cast<float>(kViewportSide)};
}

// What is drawn: a mesh (its faces, fanned into triangles) with its vertex normals, and
// optionally the freeze mask (one value per vertex: drawn tinted, hatched and outlined, so
// it reads by pattern and shape, not colour alone) or a paint texture (UDIM 1001, sampled at
// the mesh's corner UVs, laid over the clay by its alpha).
struct SurfaceView {
    const Mesh& mesh;
    std::span<const Vec3> normals;
    std::span<const float> freeze = {};
    const paint::TiledTexture* paint = nullptr;
};

// The kThumbnailSide square RGBA picture, 8-bit sRGB, alpha 0 outside the rounded tile.
Image renderThumbnail(const Camera& camera, const SurfaceView& surface);

} // namespace cumadh::thumbnails
