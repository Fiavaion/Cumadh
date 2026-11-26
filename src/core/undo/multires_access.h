#pragma once

// Undo's privileged access to a MultiresMesh (ARCHITECTURE §2.5, ADR-010).
//
// MultiresMesh's editing API derives what it stores: setPositions turns a position into
// an offset with frame.toLocal, and deleting a level frees its arrays. Undo must put
// back exactly what was stored, bit for bit, so it writes offsets, levels and the
// staleness mark directly. Only core/undo uses this class (MultiresMesh befriends it).
//
// The invariant that makes offsets enough (ADR-010): above the base, a vertex's final
// position is `smoothed + frame.toWorld(detail + visible layers)`, computed by the same
// expression the level's rebuild uses (levelFinal, sculpt_layers.h; canonicalFinal).
// MultiresMesh::setPositions keeps it (it stores the position the offset rebuilds, ADR-009), and so does
// writeStoredValues. With the invariant, a level above the base is a pure function of its detail and the
// level below, so re-smoothing a level never loses anything undo would have to restore.
//
// Undo writes are edits like any other for what depends on the positions: they are
// recorded for local re-smoothing of the levels above, and the BVH leaves owning the
// written vertices are marked dirty with their boxes refit, so the app re-uploads them
// as it does after a dab (MultiresMesh::verticesWritten).

#include "core/math/vec.h"
#include "core/multires/multires_mesh.h"
#include "core/multires/tangent_frame.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace cumadh {

// Everything deleteLowerLevels() discards: the levels below the one that became the
// base, that level's smoothed positions, frames and detail (meaningless without the
// levels below, so the mesh frees them) and its sculpt layers (the base has none; their
// visible offsets live on in its final positions), and the old base's BVH order and
// vertex-face table (seconds to rebuild on a large base).
struct LowerLevels {
    std::vector<MultiresLevel> levels;
    std::vector<Vec3> smoothed;
    std::vector<TangentFrame> frames;
    std::vector<Vec3> detail;
    LayerStack layers;
    std::shared_ptr<const BaseBvh> baseBvh;
    std::optional<CompressedRows> baseVertexFaces;
};

class MultiresUndoAccess {
  public:
    // The final position of vertex v of a level above the base, from its stored state:
    // the expression MultiresMesh::rebuildLevel evaluates, so both give the same bits.
    static Vec3 canonicalFinal(const MultiresLevel& level, uint32_t v) { return levelFinal(level, v); }

    // Levels above this one are stale (MultiresMesh::isCurrent).
    static std::size_t currentThrough(const MultiresMesh& mesh) { return mesh.m_currentThrough; }

    // Stored state of one vertex: the final position on the base, above it the base
    // detail offset (layer kBaseDetail) or layer `layer`'s offset (what a stroke delta
    // records). `layer` must exist.
    static Vec3 storedValue(const MultiresMesh& mesh, std::size_t index, uint32_t v,
                            uint32_t layer = kBaseDetail) {
        const MultiresLevel& level = mesh.m_levels[index];
        if (index == 0) {
            return level.mesh->positions[v];
        }
        return layer == kBaseDetail ? level.detail[v] : level.layers.find(layer)->offsets.at(v);
    }
    // Writes stored state back: finals on the base; the base detail or a layer's offsets
    // above it, with finals recomputed by canonicalFinal (a layer's lock does not stop
    // undo). `index` must be current and `layer` exist. Levels above become stale.
    static void writeStoredValues(MultiresMesh& mesh, std::size_t index, uint32_t layer,
                                  std::span<const uint32_t> vertices, std::span<const Vec3> values);

    // ---- Sculpt layers (core/undo/layer_commands.h) ----
    // Level `index`'s layer stack, for the layer commands to change.
    static LayerStack& layers(MultiresMesh& mesh, std::size_t index) { return mesh.m_levels[index].layers; }
    // After the layers of level `index` (current, above the base) changed: recomputes
    // the finals of `vertices` (every vertex whose total offset may have changed) and
    // treats them as written (verticesWritten: re-smoothing record, dirty BVH leaves,
    // levels above stale).
    static void refreshFinals(MultiresMesh& mesh, std::size_t index, std::span<const uint32_t> vertices);
    // Level `index`'s base detail, for merging a layer into it.
    static std::vector<Vec3>& detail(MultiresMesh& mesh, std::size_t index) {
        return mesh.m_levels[index].detail;
    }

    // Removes the highest level and returns it whole. The mesh then behaves exactly as
    // after deleteHighestLevel(). Requires more than one level.
    static MultiresLevel takeHighestLevel(MultiresMesh& mesh);
    // Puts back a level taken by takeHighestLevel (or built by buildNextLevel) on top.
    // It counts as current only if `wasCurrent` and every level below is current now;
    // a stale one re-smooths in full (what changed below it while it was away was not
    // recorded for it). The active level is unchanged; the level keeps no BVH unless
    // it is the active one.
    static void restoreHighestLevel(MultiresMesh& mesh, MultiresLevel level, bool wasCurrent);

    // deleteLowerLevels(), keeping what it discards. Requires an active level above 0.
    static LowerLevels takeLowerLevels(MultiresMesh& mesh);
    // Undoes takeLowerLevels: the levels go back below the base, the base gets its
    // arrays and BVH order back, and the level that had become the base is active
    // again, with its BVH rebuilt in the old base's order (its vertex order on the GPU
    // changes: the caller uploads it again).
    static void restoreLowerLevels(MultiresMesh& mesh, LowerLevels lower);

    // Bytes a level's arrays hold (capacities), as MultiresMesh::allocatedBytes counts.
    static std::size_t levelBytes(const MultiresLevel& level);
};

} // namespace cumadh
