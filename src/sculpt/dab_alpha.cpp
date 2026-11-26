#include "sculpt/dab_alpha.h"

#include "core/math/worker_pool.h"
#include "core/mesh/mesh.h"
#include "sculpt/stroke_sampler.h"

#include <bit>
#include <limits>
#include <utility>

namespace cumadh::sculpt {
namespace {

// Keeps the stamp's sequence apart from Spray's scatter, which starts from the same seed.
constexpr uint64_t kStampStream = 0x5354414d50ull; // "STAMP"

// Dabs with fewer vertices are modulated on the calling thread: waking the pool costs
// more than it saves (a vertex takes about 0.1 us).
constexpr std::size_t kParallelVertices = 2048;

} // namespace

uint64_t strokeSeed(const Dab& first) {
    return (uint64_t{std::bit_cast<uint32_t>(first.position.x)} << 32) ^
           std::bit_cast<uint32_t>(first.position.y) ^ std::bit_cast<uint64_t>(first.timeSeconds);
}

DabAlpha::DabAlpha(const StampOptions& stamp, std::shared_ptr<const AlphaImage> stampImage,
                   StrokeStencil stencil, const Camera& camera)
    : m_stamp(stamp), m_stampImage(std::move(stampImage)), m_stencil(std::move(stencil)), m_camera(camera),
      m_stampOn(stamp.enabled && m_stampImage != nullptr),
      m_stencilOn(m_stencil.active() && m_stencil.options.opacity > 0.0f),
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

void DabAlpha::modulate(const Mesh& level, std::span<const uint32_t> vertices, std::span<float> weights,
                        std::span<float> beforeStencil) const {
    const bool keepBeforeStencil = !beforeStencil.empty();
    const auto chunk = [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            if (weights[i] == 0.0f) { // stays 0: every factor is in [0, 1]
                if (keepBeforeStencil) {
                    beforeStencil[i] = weights[i];
                }
                continue;
            }
            const Vec3 p = level.positions[vertices[i]];
            const float stamp = m_stampOn ? stampWeight(m_frame, p) : 1.0f;
            if (keepBeforeStencil) {
                beforeStencil[i] = weights[i] * stamp;
            }
            // The product of the factors first, as factor(): the same bits.
            weights[i] *= m_stencilOn ? stamp * stencilAt(p) : stamp;
        }
    };
    if (m_pool != nullptr) {
        m_pool->parallelFor(vertices.size(), kParallelVertices, chunk);
    } else {
        chunk(0, vertices.size());
    }
}

float DabAlpha::factor(const Mesh& level, uint32_t vertex) const { return factorAt(level.positions[vertex]); }

float DabAlpha::factorAt(Vec3 p) const {
    const float stamp = m_stampOn ? stampWeight(m_frame, p) : 1.0f;
    return m_stencilOn ? stamp * stencilAt(p) : stamp;
}

float DabAlpha::stencilFactor(const Mesh& level, uint32_t vertex) const {
    return m_stencilOn ? stencilAt(level.positions[vertex]) : 1.0f;
}

float DabAlpha::stencilAt(Vec3 p) const {
    // Outside the view (behind the eye): as outside the image, which samples 0.
    constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();
    const std::optional<Vec2> pixel = m_projection(p);
    return stencilWeight(m_stencilFrame, pixel ? *pixel : Vec2{kNaN, kNaN});
}

} // namespace cumadh::sculpt
