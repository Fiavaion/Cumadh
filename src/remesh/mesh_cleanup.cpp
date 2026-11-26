#include "remesh/mesh_cleanup.h"

#include "core/mesh/normals.h"

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cumadh::remesh {
namespace {

uint64_t edgeKey(uint32_t a, uint32_t b) {
    if (a > b) {
        std::swap(a, b);
    }
    return (static_cast<uint64_t>(a) << 32) | b;
}

// Faces per undirected edge, and how many of them use it from its lower vertex.
struct EdgeUse {
    uint32_t faces = 0;
    uint32_t forward = 0;
};

std::unordered_map<uint64_t, EdgeUse> edgeUses(const Mesh& mesh, const std::vector<uint8_t>* alive) {
    std::unordered_map<uint64_t, EdgeUse> uses;
    uses.reserve(static_cast<std::size_t>(mesh.corners.size()));
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        if (alive != nullptr && !(*alive)[f]) {
            continue;
        }
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t k = 0; k < v.size(); ++k) {
            const uint32_t a = v[k];
            const uint32_t b = v[(k + 1) % v.size()];
            if (a == b) {
                continue;
            }
            EdgeUse& use = uses[edgeKey(a, b)];
            ++use.faces;
            use.forward += a < b ? 1u : 0u;
        }
    }
    return uses;
}

// Rebuilds `mesh` from the faces flagged alive, keeping their corner order.
void keepFaces(Mesh& mesh, const std::vector<uint8_t>& alive) {
    Mesh kept;
    kept.positions = std::move(mesh.positions);
    kept.freeze = std::move(mesh.freeze);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        if (alive[f]) {
            kept.addFace(mesh.faceVertices(f));
        }
    }
    mesh = std::move(kept);
}

} // namespace

MeshStats measureMesh(const Mesh& mesh) {
    MeshStats stats;
    std::vector<uint8_t> used(mesh.vertexCount(), 0);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const uint32_t n = mesh.faces[f].cornerCount;
        (n == 4 ? stats.quads : n == 3 ? stats.triangles : stats.otherFaces) += 1;
        for (const uint32_t v : mesh.faceVertices(f)) {
            used[v] = 1;
        }
    }
    for (const auto& [key, use] : edgeUses(mesh, nullptr)) {
        stats.nonManifoldEdges += use.faces > 2 ? 1 : 0;
        stats.boundaryEdges += use.faces == 1 ? 1 : 0;
        // Two faces agree on winding when they use their shared edge in opposite directions.
        stats.inconsistentEdges += use.faces == 2 && use.forward != 1 ? 1 : 0;
    }
    stats.unusedVertices = static_cast<uint64_t>(std::count(used.begin(), used.end(), uint8_t{0}));
    return stats;
}

CleanupStats cleanQuadMesh(Mesh& mesh) {
    CleanupStats stats;
    // Degenerate corners and faces.
    {
        Mesh clean;
        clean.positions = std::move(mesh.positions);
        clean.freeze = std::move(mesh.freeze);
        std::vector<uint32_t> corners;
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            const std::span<const uint32_t> v = mesh.faceVertices(f);
            corners.clear();
            for (std::size_t k = 0; k < v.size(); ++k) {
                if (v[k] != v[(k + 1) % v.size()]) {
                    corners.push_back(v[k]);
                }
            }
            std::vector<uint32_t> sorted = corners;
            std::sort(sorted.begin(), sorted.end());
            const bool repeats = std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end();
            if (corners.size() < 3 || repeats) {
                ++stats.degenerate;
                continue;
            }
            clean.addFace(corners);
        }
        mesh = std::move(clean);
    }
    // Duplicate faces (the same vertex set, in either winding).
    {
        std::vector<uint8_t> alive(mesh.faceCount(), 1);
        std::unordered_set<std::string> seen;
        std::vector<uint32_t> sorted;
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            const std::span<const uint32_t> v = mesh.faceVertices(f);
            sorted.assign(v.begin(), v.end());
            std::sort(sorted.begin(), sorted.end());
            std::string key(reinterpret_cast<const char*>(sorted.data()), sorted.size() * sizeof(uint32_t));
            if (!seen.insert(std::move(key)).second) {
                alive[f] = 0;
                ++stats.duplicates;
            }
        }
        if (stats.duplicates > 0) {
            keepFaces(mesh, alive);
        }
    }
    // Non-manifold edges: remove the smallest face around each until none is left.
    {
        std::vector<uint8_t> alive(mesh.faceCount(), 1);
        for (;;) {
            const std::unordered_map<uint64_t, EdgeUse> uses = edgeUses(mesh, &alive);
            std::unordered_map<uint64_t, uint32_t> smallest; // edge -> its smallest face
            for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
                if (!alive[f]) {
                    continue;
                }
                const std::span<const uint32_t> v = mesh.faceVertices(f);
                for (std::size_t k = 0; k < v.size(); ++k) {
                    const uint64_t key = edgeKey(v[k], v[(k + 1) % v.size()]);
                    if (uses.at(key).faces <= 2) {
                        continue;
                    }
                    const auto [it, added] = smallest.try_emplace(key, f);
                    if (!added && length(polygonNormalTimesTwoArea(mesh, f)) <
                                      length(polygonNormalTimesTwoArea(mesh, it->second))) {
                        it->second = f;
                    }
                }
            }
            if (smallest.empty()) {
                break;
            }
            for (const auto& [key, f] : smallest) {
                if (alive[f]) {
                    alive[f] = 0;
                    ++stats.nonManifold;
                }
            }
        }
        if (stats.nonManifold > 0) {
            keepFaces(mesh, alive);
        }
    }
    // Unused vertices.
    {
        std::vector<uint32_t> remap(mesh.vertexCount(), 0xffffffffu);
        for (const uint32_t v : mesh.corners) {
            remap[v] = 0;
        }
        uint32_t next = 0;
        std::vector<Vec3> positions;
        std::vector<float> freeze;
        for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
            if (remap[v] == 0xffffffffu) {
                ++stats.unusedVertices;
                continue;
            }
            remap[v] = next++;
            positions.push_back(mesh.positions[v]);
            if (!mesh.freeze.empty()) {
                freeze.push_back(mesh.freeze[v]);
            }
        }
        if (stats.unusedVertices > 0) {
            for (uint32_t& v : mesh.corners) {
                v = remap[v];
            }
            mesh.positions = std::move(positions);
            mesh.freeze = std::move(freeze);
        }
    }
    return stats;
}

} // namespace cumadh::remesh
