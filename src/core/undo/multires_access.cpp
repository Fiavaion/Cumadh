#include "core/undo/multires_access.h"

#include "core/math/parallel_for.h"

#include <algorithm>
#include <utility>

namespace cumadh {
namespace {

template <typename T>
std::size_t capacityBytes(const std::vector<T>& values) {
    return values.capacity() * sizeof(T);
}

std::size_t meshBytes(const Mesh& mesh) {
    const Adjacency& adjacency = mesh.adjacency;
    return capacityBytes(mesh.positions) + capacityBytes(mesh.faces) + capacityBytes(mesh.corners) +
           capacityBytes(mesh.uvs) + capacityBytes(adjacency.vertexFaces.starts) +
           capacityBytes(adjacency.vertexFaces.values) + capacityBytes(adjacency.vertexVertices.starts) +
           capacityBytes(adjacency.vertexVertices.values) + capacityBytes(adjacency.edges) +
           capacityBytes(adjacency.edgeFaces.starts) + capacityBytes(adjacency.edgeFaces.values);
}

} // namespace

void MultiresUndoAccess::writeStoredValues(MultiresMesh& mesh, std::size_t index, uint32_t layer,
                                           std::span<const uint32_t> vertices, std::span<const Vec3> values) {
    MultiresLevel& level = mesh.m_levels[index];
    std::vector<Vec3>& finals = level.mesh->positions;
    SculptLayer* target = index == 0 ? nullptr : level.layers.find(layer);
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const uint32_t v = vertices[i];
        if (index == 0) {
            finals[v] = values[i];
            continue;
        }
        if (target != nullptr) {
            target->offsets.write(v) = values[i];
        } else {
            level.detail[v] = values[i];
        }
        finals[v] = canonicalFinal(level, v);
    }
    mesh.verticesWritten(index, vertices);
}

void MultiresUndoAccess::refreshFinals(MultiresMesh& mesh, std::size_t index,
                                       std::span<const uint32_t> vertices) {
    if (index == 0 || vertices.empty()) {
        return;
    }
    MultiresLevel& level = mesh.m_levels[index];
    std::vector<Vec3>& finals = level.mesh->positions;
    // Each vertex on its own: a layer toggle recomputes a million of them in parallel.
    constexpr std::size_t kParallelVertices = 1u << 15;
    parallelFor(vertices.size(), kParallelVertices, [&](std::size_t begin, std::size_t end) {
        for (std::size_t i = begin; i < end; ++i) {
            finals[vertices[i]] = canonicalFinal(level, vertices[i]);
        }
    });
    mesh.verticesWritten(index, vertices);
}

MultiresLevel MultiresUndoAccess::takeHighestLevel(MultiresMesh& mesh) {
    MultiresLevel taken = std::move(mesh.m_levels.back());
    mesh.deleteHighestLevel(); // pops the moved-from entry and clamps active and current
    return taken;
}

void MultiresUndoAccess::restoreHighestLevel(MultiresMesh& mesh, MultiresLevel level, bool wasCurrent) {
    const std::size_t top = mesh.highestLevel();
    if (mesh.m_active != top + 1) {
        level.bvh.reset(); // only the shown level keeps one
    }
    mesh.m_levels.push_back(std::move(level));
    // The level was consistent with the one below when it was taken; if that one is
    // current now it holds the same finals (history is linear), so the level still is.
    if (wasCurrent && mesh.m_currentThrough == top) {
        mesh.m_currentThrough = top + 1;
    } else {
        // Edits of the level below while it was the highest recorded nothing for this
        // one, so a partial re-smoothing would miss them.
        mesh.m_editsUnknown = true;
    }
}

LowerLevels MultiresUndoAccess::takeLowerLevels(MultiresMesh& mesh) {
    LowerLevels lower;
    const auto removed = static_cast<std::ptrdiff_t>(mesh.m_active);
    lower.levels.assign(std::make_move_iterator(mesh.m_levels.begin()),
                        std::make_move_iterator(mesh.m_levels.begin() + removed));
    MultiresLevel& newBase = mesh.m_levels[mesh.m_active];
    lower.smoothed = std::move(newBase.smoothed);
    lower.frames = std::move(newBase.frames);
    lower.detail = std::move(newBase.detail);
    lower.layers = std::move(newBase.layers);
    newBase.layers = LayerStack{};
    lower.baseBvh = mesh.m_baseBvh;
    lower.baseVertexFaces = std::move(mesh.m_baseVertexFaces);
    mesh.deleteLowerLevels(); // erases the moved-from entries and renumbers
    return lower;
}

void MultiresUndoAccess::restoreLowerLevels(MultiresMesh& mesh, LowerLevels lower) {
    const std::size_t count = lower.levels.size();
    MultiresLevel& base = mesh.m_levels.front();
    base.smoothed = std::move(lower.smoothed);
    base.frames = std::move(lower.frames);
    base.detail = std::move(lower.detail);
    base.layers = std::move(lower.layers);
    mesh.m_levels.insert(mesh.m_levels.begin(), std::make_move_iterator(lower.levels.begin()),
                         std::make_move_iterator(lower.levels.end()));
    // The restored levels are the ones that were current when they were taken, and the
    // base's finals are back to what they were then, so staleness only shifts up.
    mesh.m_currentThrough += count;
    mesh.m_active = count;
    // The old base's order again: every level's BVH and recorded edit named faces of the
    // base that was removed.
    mesh.m_baseBvh = std::move(lower.baseBvh);
    mesh.m_baseVertexFaces = std::move(lower.baseVertexFaces);
    for (MultiresLevel& level : mesh.m_levels) {
        level.bvh.reset();
    }
    mesh.m_edits.clear();
    mesh.m_editsUnknown = mesh.m_currentThrough < mesh.highestLevel();
    mesh.ensureBvh(count);
}

std::size_t MultiresUndoAccess::levelBytes(const MultiresLevel& level) {
    const std::size_t mesh = level.mesh ? sizeof(Mesh) + meshBytes(*level.mesh) : 0;
    return mesh + capacityBytes(level.smoothed) + capacityBytes(level.frames) + capacityBytes(level.detail) +
           level.layers.byteSize();
}

} // namespace cumadh
