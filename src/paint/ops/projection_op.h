#pragma once

// MUDBOX_PARITY §9 "Projection (image stamp with screen-space projection)": an image laid
// over the viewport, placed like a stencil (§5: centre, angle, scale in screen pixels;
// sculpt/stencil.h's mapping, reused through makeStencilFrame and stencilUv), and painted
// onto the surface wherever the brush goes: each texel takes the image's colour at the
// pixel its surface point projects to through the stroke's camera, with the image's
// alpha as coverage, capped like the Paint Brush (paint_op.h).
//
// Only surface facing the camera receives the image (the texel's triangle normal
// towards the eye): the back of a thin part under the brush is not painted through.
// Points hidden behind other surface but facing the camera are painted (there is no
// depth test: a dab reaches only the surface within its world sphere around the hit
// point, so occluders are rare; a depth test needs the renderer's depth, a later slice).
// Outside the image, or behind the eye, nothing is painted.

#include "core/scene/navigation.h"
#include "paint/ops/paint_op.h"
#include "sculpt/stencil.h"

#include <memory>

namespace cumadh::paint {

class ProjectionOp final : public PaintOp {
  public:
    ProjectionOp(std::shared_ptr<const ProjectionImage> image, const sculpt::StencilPlacement& placement,
                 const Camera& camera);
    PaintBrushKind kind() const override { return PaintBrushKind::Projection; }
    void prepareDab(const PaintDab& dab, std::span<const TileKey> tiles,
                    const StrokeStartTiles& start) override;
    Rgba source(const TexelPoint& texel) const override;

  private:
    std::shared_ptr<const ProjectionImage> m_image;
    sculpt::StencilFrame m_frame;
    Camera m_camera;
    PixelProjection m_projection;
};

} // namespace cumadh::paint
