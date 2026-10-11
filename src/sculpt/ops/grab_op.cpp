#include "sculpt/ops/grab_op.h"

namespace cre::sculpt {

void GrabOp::apply(const BrushInput& input, std::span<Vec3> positions) const {
    for (std::size_t i = 0; i < input.vertices.size(); ++i) {
        positions[i] = input.latched[i] + input.dab.grabOffset * input.weights[i];
    }
}

} // namespace cre::sculpt
