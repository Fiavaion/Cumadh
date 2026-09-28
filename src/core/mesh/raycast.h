#pragma once

// Ray-mesh intersection on the CPU, for picking a point on the surface under the
// cursor (MUDBOX_PARITY §2, "Tumble on object").
//
// This is a linear scan over every triangle of every face (fan triangulation), which
// is fine for a single click on an M1-sized mesh. M2 replaces it with a BVH query
// (ARCHITECTURE §2.2) for brush dabs.

#include "core/math/ray.h"
#include "core/math/vec.h"

#include <cstdint>
#include <optional>

namespace cre {

struct Mesh;

struct RayHit {
    float distance = 0.0f; // along the ray, in units of ray.direction
    Vec3 point;
    uint32_t face = 0;
};

// The nearest hit in front of the ray origin (distance > 0), or nothing. Both sides of
// every face count as surface: an open mesh seen from behind can still be picked.
std::optional<RayHit> raycast(const Mesh& mesh, const Ray& ray);

} // namespace cre
