#include "paint/ops/projection_op.h"

#include <utility>

namespace cumadh::paint {

ProjectionOp::ProjectionOp(std::shared_ptr<const ProjectionImage> image,
                           const sculpt::StencilPlacement& placement, const Camera& camera)
    : m_image(std::move(image)), m_camera(camera), m_projection(camera, Vec2{1.0f, 1.0f}) {
    if (m_image) {
        m_frame = sculpt::makeStencilFrame(sculpt::StencilOptions{}, placement, m_image->width(),
                                           m_image->height());
    }
}

void ProjectionOp::prepareDab(const PaintDab& dab, std::span<const TileKey> /*tiles*/,
                              const StrokeStartTiles& /*start*/) {
    m_projection = PixelProjection(m_camera, dab.viewportPixels);
}

Rgba ProjectionOp::source(const TexelPoint& texel) const {
    if (!m_image) {
        return {};
    }
    const Vec3 towardsEye = m_camera.projection == ProjectionMode::Orthographic
                                ? -m_camera.forward()
                                : m_camera.eye() - texel.world;
    if (!(dot(texel.normal, towardsEye) > 0.0f)) {
        return {}; // facing away
    }
    const std::optional<Vec2> pixel = m_projection(texel.world);
    if (!pixel) {
        return {};
    }
    return m_image->sampleClamped(sculpt::stencilUv(m_frame, *pixel));
}

} // namespace cumadh::paint
