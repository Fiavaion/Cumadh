#include "sculpt/dab_alpha.h"

#include "core/mesh/mesh.h"
#include "sculpt/stroke_sampler.h"

#include <bit>
#include <limits>
#include <utility>

namespace cre::sculpt {
namespace {

// Keeps the stamp's sequence apart from Spray's scatter, which starts from the same seed.
constexpr uint64_t kStampStream = 0x5354414d50ull; // "STAMP"

} // namespace

uint64_t strokeSeed(const Dab& first) {
    return (uint64_t{std::bit_cast<uint32_t>(first.position.x)} << 32) ^
           std::bit_cast<uint32_t>(first.position.y) ^ std::bit_cast<uint64_t>(first.timeSeconds);
}

DabAlpha::DabAlpha(const StampOptions& stamp, std::shared_ptr<const AlphaImage> stampImage,
                   StrokeStencil stencil, const Camera& camera)
    : m_stamp(stamp), m_stampImage(std::move(stampImage)), m_stencil(std::move(stencil)), m_camera(camera),
      m_stampOn(stamp.enabled && m_stampImage != nullptr), m_stencilOn(m_stencil.active()),
      m_projection(camera, Vec2{1.0f, 1.0f}) {
    if (m_stencilOn) {
        m_stencilFrame = makeStencilFrame(m_stencil.options, m_stencil.placement, *m_stencil.image);
    }
}

void DabAlpha::seed(const Dab& first) {
    if (!m_seeded) {
        m_random = StampRandom(strokeSeed(first) ^ kStampStream);
        m_seeded = true;
    }
}

void DabAlpha::place(const StampDabGeometry& geometry, Vec2 viewportPixels) {
    if (m_stampOn) {
        m_frame = makeStampDabFrame(m_stamp, *m_stampImage, geometry, m_random);
    }
    if (m_stencilOn) {
        m_projection = PixelProjection(m_camera, viewportPixels);
    }
}

void DabAlpha::placeMirror(Vec3 centre, Vec3 axisU, Vec3 axisV) {
    m_frame.centre = centre;
    m_frame.axisU = axisU;
    m_frame.axisV = axisV;
}

void DabAlpha::modulate(const Mesh& level, std::span<const uint32_t> vertices,
                        std::span<float> weights) const {
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        weights[i] *= factor(level, vertices[i]);
    }
}

float DabAlpha::factor(const Mesh& level, uint32_t vertex) const {
    // Outside the view (behind the eye): as outside the image, which samples 0.
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    const Vec3 p = level.positions[vertex];
    float factor = 1.0f;
    if (m_stampOn) {
        factor *= stampWeight(m_frame, p);
    }
    if (m_stencilOn) {
        const std::optional<Vec2> pixel = m_projection(p);
        factor *= stencilWeight(m_stencilFrame, pixel ? *pixel : Vec2{kNaN, kNaN});
    }
    return factor;
}

} // namespace cre::sculpt
