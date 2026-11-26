#pragma once

// Axis-aligned bounding box.

#include "core/math/vec.h"

#include <algorithm>
#include <limits>
#include <span>

namespace cumadh {

struct Aabb {
    // An empty box: min above max, so the first extend() sets both to the point.
    Vec3 min{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(),
             std::numeric_limits<float>::max()};
    Vec3 max{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(),
             std::numeric_limits<float>::lowest()};

    bool empty() const { return min.x > max.x || min.y > max.y || min.z > max.z; }

    void extend(Vec3 p) {
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
    }

    Vec3 center() const { return (min + max) * 0.5f; }
    Vec3 size() const { return max - min; }

    // Radius of the sphere around center() that encloses the box (half the diagonal).
    float radius() const { return length(size()) * 0.5f; }
};

inline Aabb boundsOf(std::span<const Vec3> points) {
    Aabb box;
    for (const Vec3& p : points) {
        box.extend(p);
    }
    return box;
}

} // namespace cumadh
