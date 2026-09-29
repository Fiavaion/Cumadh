#include "core/multires/tangent_frame.h"

#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"

#include <cmath>
#include <cstdint>

namespace cre {
namespace {

// A projected tangent shorter than this fraction of its edge counts as vanished.
constexpr float kVanishingTangent = 1e-6f;

bool isZero(Vec3 v) { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }

} // namespace

Vec3 anyPerpendicular(Vec3 normal) {
    const float ax = std::fabs(normal.x);
    const float ay = std::fabs(normal.y);
    const float az = std::fabs(normal.z);
    Vec3 axis{1, 0, 0};
    if (ay < ax && ay <= az) {
        axis = {0, 1, 0};
    } else if (az < ax && az < ay) {
        axis = {0, 0, 1};
    }
    return normalize(cross(normal, axis));
}

std::vector<TangentFrame> computeTangentFrames(const Mesh& topology, std::span<const Vec3> positions) {
    std::vector<TangentFrame> frames(positions.size());
    computeTangentFrames(topology, positions, frames);
    return frames;
}

void computeTangentFrames(const Mesh& topology, std::span<const Vec3> positions,
                          std::span<TangentFrame> frames) {
    // Pass 1: area-weighted normals summed into the frames, and each vertex's first
    // non-degenerate outgoing edge (in face order) kept as its raw tangent. A zero
    // tangent means "not found yet", so no extra per-vertex array is needed.
    for (TangentFrame& frame : frames) {
        frame = TangentFrame{Vec3{}, Vec3{}};
    }
    for (uint32_t face = 0; face < topology.faceCount(); ++face) {
        const std::span<const uint32_t> verts = topology.faceVertices(face);
        const Vec3 weighted = polygonNormalTimesTwoArea(topology, positions, face);
        for (std::size_t i = 0; i < verts.size(); ++i) {
            TangentFrame& frame = frames[verts[i]];
            frame.normal += weighted;
            if (isZero(frame.tangent)) {
                frame.tangent = positions[verts[(i + 1) % verts.size()]] - positions[verts[i]];
            }
        }
    }

    // Pass 2: normalise, and make the tangent perpendicular to the normal.
    for (TangentFrame& frame : frames) {
        const Vec3 normal = normalize(frame.normal);
        if (isZero(normal)) {
            frame = TangentFrame{}; // no faces, or only zero-area ones: the world frame
            continue;
        }
        const float edgeLength = length(frame.tangent);
        const Vec3 projected = frame.tangent - normal * dot(frame.tangent, normal);
        const float projectedLength = length(projected);
        frame.normal = normal;
        frame.tangent = projectedLength > kVanishingTangent * edgeLength && projectedLength > 0.0f
                            ? projected / projectedLength
                            : anyPerpendicular(normal);
    }
}

} // namespace cre
