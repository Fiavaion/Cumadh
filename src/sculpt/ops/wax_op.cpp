#include "sculpt/ops/wax_op.h"

#include "core/mesh/mesh.h"

#include <algorithm>

namespace cumadh::sculpt {

void WaxOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const float sign = input.dab.invert ? -1.0f : 1.0f;
    const Vec3 n = input.dab.planeNormal;
    const float capHeight = input.dab.radius * kCap;
    const Vec3 cap = input.dab.planeOrigin + n * (sign * capHeight);
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        const Vec3 p = input.level.positions[input.vertices[i]];
        const float gap = sign * dot(cap - p, n); // > 0: short of the cap
        const float soft = std::clamp(gap / capHeight, 0.0f, 1.0f);
        const float rise = input.weights[i] * input.dab.radius * kRate * soft;
        positions[i] = p + n * (sign * rise);
    }
}

} // namespace cumadh::sculpt
