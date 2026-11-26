#include "sculpt/ops/scrape_op.h"

#include "core/mesh/mesh.h"

#include <cmath>

namespace cumadh::sculpt {

void ScrapeOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const Vec3 n = input.dab.planeNormal;
    const float sign = input.dab.invert ? -1.0f : 1.0f;
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        const Vec3 p = input.level.positions[input.vertices[i]];
        const float height = dot(p - input.dab.planeOrigin, n);
        const float t = std::fmin(1.0f, kGain * input.weights[i]);
        positions[i] = sign * height > 0.0f ? p - n * (height * t) : p;
    }
}

} // namespace cumadh::sculpt
