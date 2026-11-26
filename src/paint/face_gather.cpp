#include "paint/face_gather.h"

#include "core/bvh/level_bvh.h"
#include "core/mesh/mesh.h"

#include <algorithm>

namespace cumadh::paint {
namespace {

// Squared distance from `p` to the box (0 inside).
float distanceSquared(const Aabb& box, Vec3 p) {
    const float dx = std::max({box.min.x - p.x, 0.0f, p.x - box.max.x});
    const float dy = std::max({box.min.y - p.y, 0.0f, p.y - box.max.y});
    const float dz = std::max({box.min.z - p.z, 0.0f, p.z - box.max.z});
    return dx * dx + dy * dy + dz * dz;
}

} // namespace

void gatherFaces(const LevelBvh& bvh, const Mesh& level, Vec3 centre, float radius,
                 std::vector<uint32_t>& faces) {
    const std::vector<LevelBvh::Node>& nodes = bvh.nodes();
    if (nodes.empty()) {
        return;
    }
    const float r2 = radius * radius;
    std::vector<uint32_t> stack{0};
    while (!stack.empty()) {
        const uint32_t n = stack.back();
        stack.pop_back();
        const LevelBvh::Node& node = nodes[n];
        if (node.bounds.empty() || distanceSquared(node.bounds, centre) > r2) {
            continue;
        }
        if (node.leaf == LevelBvh::kNoIndex) {
            stack.push_back(node.right); // the second child after the first
            stack.push_back(n + 1);
            continue;
        }
        const LevelBvh::Leaf& leaf = bvh.leaves()[node.leaf];
        for (uint32_t cell = leaf.cellBegin; cell < leaf.cellEnd; ++cell) {
            const FaceRun run = bvh.faceRun(cell);
            for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                Aabb box;
                for (const uint32_t v : level.faceVertices(f)) {
                    box.extend(level.positions[v]);
                }
                if (distanceSquared(box, centre) <= r2) {
                    faces.push_back(f);
                }
            }
        }
    }
}

} // namespace cumadh::paint
