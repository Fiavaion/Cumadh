#include "remesh_test_meshes.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_map>

namespace cumadh::remesh_test {
namespace {

// splitmix64: a small, portable generator (the standard engines' distributions differ
// between standard libraries).
struct Rng {
    uint64_t state;
    uint64_t next() {
        uint64_t z = (state += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    float unit() { return static_cast<float>(next() >> 40) / static_cast<float>(1ull << 24); } // [0, 1)
};

// The cube's surface as an n x n grid per face, each cell split along a random diagonal.
// `place` maps a lattice point (cube coordinates in [-1, 1]^3, jittered by `jitter` of a
// cell when `jitter` is not 0) to its position. Outward winding.
Mesh cubeGrid(uint32_t n, uint32_t seed, float jitter, const std::function<Vec3(Vec3)>& place) {
    Rng rng{seed * 0x51ed270b2a7c5f1dull + 1};
    Mesh mesh;
    std::unordered_map<uint64_t, uint32_t> index;
    const float cell = 2.0f / static_cast<float>(n);
    const auto vertex = [&](uint32_t i, uint32_t j, uint32_t k) {
        const uint64_t key = (static_cast<uint64_t>(i) << 42) | (static_cast<uint64_t>(j) << 21) | k;
        const auto [it, added] = index.try_emplace(key, mesh.vertexCount());
        if (added) {
            Vec3 c = Vec3{static_cast<float>(i), static_cast<float>(j), static_cast<float>(k)} * cell -
                     Vec3{1.0f, 1.0f, 1.0f};
            if (jitter != 0.0f) {
                c = c + Vec3{rng.unit() - 0.5f, rng.unit() - 0.5f, rng.unit() - 0.5f} * (jitter * cell);
            }
            mesh.positions.push_back(place(c));
        }
        return it->second;
    };
    for (int axis = 0; axis < 3; ++axis) {
        for (int side = 0; side < 2; ++side) {
            const uint32_t fixed = side == 0 ? 0 : n;
            const auto at = [&](uint32_t a, uint32_t b) {
                uint32_t l[3];
                l[axis] = fixed;
                l[(axis + 1) % 3] = a;
                l[(axis + 2) % 3] = b;
                return vertex(l[0], l[1], l[2]);
            };
            for (uint32_t a = 0; a < n; ++a) {
                for (uint32_t b = 0; b < n; ++b) {
                    uint32_t q[4] = {at(a, b), at(a + 1, b), at(a + 1, b + 1), at(a, b + 1)};
                    if (side == 0) { // the cell's (a, b) frame faces inwards on the low side
                        std::swap(q[1], q[3]);
                    }
                    if (rng.next() & 1) {
                        mesh.addFace({q[0], q[1], q[2]});
                        mesh.addFace({q[0], q[2], q[3]});
                    } else {
                        mesh.addFace({q[0], q[1], q[3]});
                        mesh.addFace({q[1], q[2], q[3]});
                    }
                }
            }
        }
    }
    return mesh;
}

uint32_t cellsFor(uint64_t triangles) {
    return static_cast<uint32_t>(std::max(2.0, std::round(std::sqrt(static_cast<double>(triangles) / 12.0))));
}

} // namespace

float scanRadius(Vec3 u) {
    const float f1 = std::sin(3.0f * u.x + 1.0f) * std::sin(2.0f * u.y + 0.5f) * std::cos(u.z);
    const float f2 = std::sin(17.0f * u.x) * std::sin(19.0f * u.y + 1.0f) * std::sin(13.0f * u.z + 2.0f);
    const float f3 = std::sin(53.0f * u.x + 7.0f) * std::sin(47.0f * u.y) * std::sin(41.0f * u.z + 3.0f);
    return 1.0f + 0.06f * f1 + 0.02f * f2 + 0.006f * f3;
}

float symmetricRadius(Vec3 u) {
    const float f1 = std::cos(3.0f * u.x) * std::sin(2.0f * u.y + 0.5f) * std::cos(u.z);
    const float f2 = std::cos(17.0f * u.x) * std::sin(19.0f * u.y + 1.0f) * std::sin(13.0f * u.z + 2.0f);
    const float f3 = std::cos(53.0f * u.x) * std::sin(47.0f * u.y) * std::sin(41.0f * u.z + 3.0f);
    return 1.0f + 0.06f * f1 + 0.02f * f2 + 0.006f * f3;
}

Mesh makeScanLikeMesh(uint64_t triangles, uint32_t seed) {
    return cubeGrid(cellsFor(triangles), seed, 0.6f, [](Vec3 c) {
        const Vec3 u = normalize(c);
        return u * scanRadius(u);
    });
}

Mesh makeSymmetricMesh(uint64_t triangles, uint32_t seed) {
    return cubeGrid(cellsFor(triangles), seed, 0.6f, [](Vec3 c) {
        const Vec3 u = normalize(c);
        return u * symmetricRadius(u);
    });
}

Mesh makeBoxMesh(uint32_t n) {
    return cubeGrid(n, 7, 0.0f, [](Vec3 c) { return c; });
}

} // namespace cumadh::remesh_test
