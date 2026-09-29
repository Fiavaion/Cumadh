#pragma once

// Undo's privileged access to a MultiresMesh (ARCHITECTURE §2.5, ADR-009).
//
// MultiresMesh's editing API derives what it stores: setPositions turns a position into
// an offset with frame.toLocal, and deleting a level frees its arrays. Undo must put
// back exactly what was stored, bit for bit, so it writes offsets, levels and the
// staleness mark directly. Only core/undo uses this class (MultiresMesh befriends it).
//
// The invariant that makes offsets enough (ADR-009): above the base, a vertex's final
// position is `smoothed + frame.toWorld(detail)`, computed by the same expression the
// level's rebuild uses (canonicalFinal). setPositions stores the brush's position
// instead, which differs from that by rounding; StrokeRecorder::endStroke therefore
// rewrites the finals of the vertices a stroke touched with canonicalFinal. With the
// invariant, a level above the base is a pure function of its detail and the level
// below, so re-smoothing a level never loses anything undo would have to restore.

#include "core/math/vec.h"
#include "core/multires/multires_mesh.h"
#include "core/multires/tangent_frame.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cre {

// Everything deleteLowerLevels() discards: the levels below the one that became the
// base, and that level's smoothed positions, frames and detail (meaningless without
// the levels below, so the mesh frees them).
struct LowerLevels {
    std::vector<MultiresLevel> levels;
    std::vector<Vec3> smoothed;
    std::vector<TangentFrame> frames;
    std::vector<Vec3> detail;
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

    // Rewrites the finals of `vertices` on level `index` (> 0, current) with
    // canonicalFinal. Levels above become stale, as after any edit of `index`.
    static void canonicalise(MultiresMesh& mesh, std::size_t index, std::span<const uint32_t> vertices);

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
    // It counts as current only if `wasCurrent` and every level below is current now.
    // The active level is unchanged.
    static void restoreHighestLevel(MultiresMesh& mesh, MultiresLevel level, bool wasCurrent);

    // deleteLowerLevels(), keeping what it discards. Requires an active level above 0.
    static LowerLevels takeLowerLevels(MultiresMesh& mesh);
    // Undoes takeLowerLevels: the levels go back below the base, the base gets its
    // arrays back, and the level that had become the base is active again.
    static void restoreLowerLevels(MultiresMesh& mesh, LowerLevels lower);

    // Bytes a level's arrays hold (capacities), as MultiresMesh::allocatedBytes counts.
    static std::size_t levelBytes(const MultiresLevel& level);
};

} // namespace cre
