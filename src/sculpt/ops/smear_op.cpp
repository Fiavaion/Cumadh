#include "sculpt/ops/smear_op.h"

#include "core/mesh/mesh.h"

namespace cumadh::sculpt {

void SmearOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    const Vec3 n = input.dab.averageNormal;
    const Vec3 slide = input.dab.grabOffset - n * dot(input.dab.grabOffset, n);
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        positions[i] = input.latched[i] + slide * input.weights[i];
    }
}

} // namespace cumadh::sculpt
