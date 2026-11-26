#pragma once

// A ray in world space, for picking.

#include "core/math/vec.h"

namespace cumadh {

struct Ray {
    Vec3 origin;
    Vec3 direction; // unit length
};

} // namespace cumadh
