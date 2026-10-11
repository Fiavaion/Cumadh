#pragma once

// A ray in world space, for picking.

#include "core/math/vec.h"

namespace cre {

struct Ray {
    Vec3 origin;
    Vec3 direction; // unit length
};

} // namespace cre
