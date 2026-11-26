#include "remesh/closest_point.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace cumadh::remesh {
namespace {

float boxDistanceSquared(const Aabb& box, Vec3 p) {
    const float dx = std::max({box.min.x - p.x, 0.0f, p.x - box.max.x});
    const float dy = std::max({box.min.y - p.y, 0.0f, p.y - box.max.y});
    const float dz = std::max({box.min.z - p.z, 0.0f, p.z - box.max.z});
    return dx * dx + dy * dy + dz * dz;
}

} // namespace

// Ericson, Real-Time Collision Detection, 5.1.5: the Voronoi regions of the vertices, the
// edges and the face, in that order.
Vec3 closestOnTriangle(Vec3 p, Vec3 a, Vec3 b, Vec3 c) {
    const Vec3 ab = b - a;
    const Vec3 ac = c - a;
    const Vec3 ap = p - a;
    const float d1 = dot(ab, ap);
    const float d2 = dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) {
        return {1.0f, 0.0f, 0.0f};
    }
    const Vec3 bp = p - b;
    const float d3 = dot(ab, bp);
    const float d4 = dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) {
        return {0.0f, 1.0f, 0.0f};
    }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float v = d1 / (d1 - d3);
        return {1.0f - v, v, 0.0f};
    }
    const Vec3 cp = p - c;
    const float d5 = dot(ab, cp);
    const float d6 = dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) {
        return {0.0f, 0.0f, 1.0f};
    }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float w = d2 / (d2 - d6);
        return {1.0f - w, 0.0f, w};
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {0.0f, 1.0f - w, w};
    }
    const float sum = va + vb + vc;
    if (!(sum > 0.0f)) { // a degenerate triangle: its first corner
        return {1.0f, 0.0f, 0.0f};
    }
    const float v = vb / sum;
    const float w = vc / sum;
    return {1.0f - v - w, v, w};
}

ClosestPoint closestPoint(const LevelBvh& bvh, const Mesh& mesh, Vec3 p, float maxDistance) {
    ClosestPoint best;
    std::size_t bestFan = 0; // the fan triangle of best.face
    float bestSquared = maxDistance >= std::sqrt(std::numeric_limits<float>::max())
                            ? std::numeric_limits<float>::max()
                            : maxDistance * maxDistance;
    const std::vector<LevelBvh::Node>& nodes = bvh.nodes();
    if (nodes.empty()) {
        return best;
    }
    std::vector<std::pair<float, uint32_t>> stack; // (box distance squared, node)
    stack.reserve(64);
    stack.emplace_back(boxDistanceSquared(nodes[0].bounds, p), 0u);
    while (!stack.empty()) {
        const auto [boxDistance, index] = stack.back();
        stack.pop_back();
        if (boxDistance > bestSquared) {
            continue;
        }
        const LevelBvh::Node& node = nodes[index];
        if (node.leaf == LevelBvh::kNoIndex) {
            const uint32_t left = index + 1;
            const uint32_t right = node.right;
            const float dl = boxDistanceSquared(nodes[left].bounds, p);
            const float dr = boxDistanceSquared(nodes[right].bounds, p);
            // The nearer child is popped first.
            if (dl <= dr) {
                stack.emplace_back(dr, right);
                stack.emplace_back(dl, left);
            } else {
                stack.emplace_back(dl, left);
                stack.emplace_back(dr, right);
            }
            continue;
        }
        for (uint32_t cell = node.cellBegin; cell < node.cellEnd; ++cell) {
            const FaceRun run = bvh.faceRun(cell);
            for (uint32_t f = run.first; f < run.first + run.count; ++f) {
                const std::span<const uint32_t> v = mesh.faceVertices(f);
                for (std::size_t k = 1; k + 1 < v.size(); ++k) {
                    const std::array<uint32_t, 3> tri{v[0], v[k], v[k + 1]};
                    const Vec3 a = mesh.positions[tri[0]];
                    const Vec3 b = mesh.positions[tri[1]];
                    const Vec3 c = mesh.positions[tri[2]];
                    const Vec3 w = closestOnTriangle(p, a, b, c);
                    const Vec3 q = a * w.x + b * w.y + c * w.z;
                    const Vec3 d = q - p;
                    const float squared = dot(d, d);
                    const bool better =
                        squared < bestSquared || (squared == bestSquared && best.found &&
                                                  (f < best.face || (f == best.face && k < bestFan)));
                    if (better || (!best.found && squared <= bestSquared)) {
                        bestSquared = squared;
                        bestFan = k;
                        best.found = true;
                        best.point = q;
                        best.face = f;
                        best.triangle = tri;
                        best.barycentric = w;
                    }
                }
            }
        }
    }
    if (best.found) {
        best.distance = std::sqrt(bestSquared);
    }
    return best;
}

} // namespace cumadh::remesh
