#pragma once

// Undo's privileged access to a MultiresMesh (ARCHITECTURE §2.5, ADR-010).
//
// MultiresMesh's editing API derives what it stores: setPositions turns a position into
// an offset with frame.toLocal, and deleting a level frees its arrays. Undo must put
// back exactly what was stored, bit for bit, so it writes offsets, levels and the
// staleness mark directly. Only core/undo uses this class (MultiresMesh befriends it).
//
// The invariant that makes offsets enough (ADR-010): above the base, a vertex's final
// position is `smoothed + frame.toWorld(detail)`, computed by the same expression the
// level's rebuild uses (canonicalFinal). MultiresMesh::setPositions keeps it (it stores
// the position the offset rebuilds, ADR-009), and so does writeStoredValues. With the
// invariant, a level above the base is a pure function of its detail and the level
// below, so re-smoothing a level never loses anything undo would have to restore.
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

namespace cre {

// Everything deleteLowerLevels() discards: the levels below the one that became the
// base, that level's smoothed positions, frames and detail (meaningless without the
// levels below, so the mesh frees them), and the old base's BVH order and vertex-face
// table (seconds to rebuild on a large base).
struct LowerLevels {
    std::vector<MultiresLevel> levels;
    std::vector<Vec3> smoothed;
    std::vector<TangentFrame> frames;
    std::vector<Vec3> detail;
    std::shared_ptr<const BaseBvh> baseBvh;
    std::optional<CompressedRows> baseVertexFaces;
};

class MultiresUndoAccess {
  public:
    // The final position of vertex v of a level above the base, from its stored state:
    // the expression MultiresMesh::rebuildLevel evaluates, so both give the same bits.
    static Vec3 canonicalFinal(const MultiresLevel& level, uint32_t v) {
        return level.smoothed[v] + level.frames[v].toWorld(level.detail[v]);
    }

    // Levels above this one are stale (MultiresMesh::isCurrent).
    static std::size_t currentThrough(const MultiresMesh& mesh) { return mesh.m_currentThrough; }

    // Stored state of one vertex: the final position on the base, the detail offset
    // above it (what a stroke delta records).
    static Vec3 storedValue(const MultiresMesh& mesh, std::size_t index, uint32_t v) {
        const MultiresLevel& level = mesh.m_levels[index];
        return index == 0 ? level.mesh->positions[v] : level.detail[v];
    }
    // Writes stored state back: finals on the base; detail above it, with finals
    // recomputed by canonicalFinal. `index` must be current. Levels above become stale.
    static void writeStoredValues(MultiresMesh& mesh, std::size_t index, std::span<const uint32_t> vertices,
                                  std::span<const Vec3> values);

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

} // namespace cre
