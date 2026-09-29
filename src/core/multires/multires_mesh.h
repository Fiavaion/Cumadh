#pragma once

// A multiresolution mesh: a base mesh and its Catmull-Clark subdivision levels
// (ARCHITECTURE §2.2, PRD D6/D7, ADR-008; MUDBOX_PARITY §7 "Levels", §8 Page Up/Down and
// Shift+D, §11 Mesh menu "Add level, Delete level").
//
// Level 0 is the base mesh. Level k > 0 is one Catmull-Clark step above level k - 1 and
// keeps, per vertex:
//   smoothed  the subdivided position of level k - 1's final positions (subdivision.h);
//   frames    the tangent frame of `smoothed` (tangent_frame.h);
//   detail    the sculpted offset in that frame: the implicit base layer. The sculpt
//             layer stack of M3 adds more offset arrays next to it;
//   final     smoothed + frame.toWorld(detail): what is drawn, picked and edited. It is
//             the level's mesh positions.
//
// Rebuild rule (ARCHITECTURE §2.2): editing level n changes its final positions, which
// makes every level above n stale. Updating a stale level k re-smooths it from level
// k - 1, recomputes its frames and re-applies its unchanged detail. Detail therefore
// survives edits below it and turns with the surface, as it does in Mudbox. Updates
// are lazy: they happen when a stale level is shown (setActiveLevel) or built on.
//
// Levels are refined one step at a time with a short-lived OpenSubdiv refiner, so
// nothing but the arrays above is kept between operations; re-smoothing a level
// rebuilds that refiner (seconds for tens of millions of faces, docs/STATUS.md M2).
//
// Threads: a MultiresMesh has one writer at a time (ARCHITECTURE §7). buildNextLevel()
// is const and may run on a worker while other threads only read. Level meshes are
// held by shared_ptr so a render-thread upload job can keep the mesh it reads alive
// even if the level is deleted meanwhile; they must not be written while it reads.
//
// Copying copies every level (a copy never shares a mesh with the original).

#include "core/math/vec.h"
#include "core/mesh/mesh.h"
#include "core/multires/memory_estimate.h"
#include "core/multires/tangent_frame.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cre {

struct MultiresLevel {
    std::shared_ptr<Mesh> mesh; // topology, UVs, and the final positions
    // One per vertex above the base; empty at level 0.
    std::vector<Vec3> smoothed;
    std::vector<TangentFrame> frames;
    std::vector<Vec3> detail;
    // Unique edges, for estimating the level above. Unknown for an imported base until
    // its first level is built (counting 20 M faces takes most of a second, and most
    // imports are never subdivided); counts() counts them when asked.
    std::optional<uint64_t> edgeCount;
};

// A built level not yet added (buildNextLevel), or why it could not be built.
struct LevelBuild {
    std::optional<MultiresLevel> level;
    std::string error;
};

enum class AddLevelStatus { Added, OverBudget, Failed };

struct AddLevelResult {
    AddLevelStatus status = AddLevelStatus::Failed;
    MemoryEstimate estimate; // what the new level costs (or would have)
    std::string error;       // Failed: why
};

class MultiresMesh {
  public:
    // One empty base level.
    MultiresMesh();
    // A mesh without levels is a multires mesh with only its base, so readers and
    // tests can go on building scene objects from plain meshes.
    MultiresMesh(Mesh base);

    MultiresMesh(const MultiresMesh& other);
    MultiresMesh& operator=(const MultiresMesh& other);
    // Moving leaves `other` as one empty base level.
    MultiresMesh(MultiresMesh&& other) noexcept;
    MultiresMesh& operator=(MultiresMesh&& other) noexcept;
    ~MultiresMesh();

    std::size_t levelCount() const { return m_levels.size(); }
    std::size_t highestLevel() const { return m_levels.size() - 1; }
    std::size_t activeLevel() const { return m_active; }

    const Mesh& base() const { return *m_levels.front().mesh; }
    const Mesh& active() const { return *m_levels[m_active].mesh; }
    const Mesh& level(std::size_t index) const { return *m_levels[index].mesh; }
    std::shared_ptr<const Mesh> sharedLevel(std::size_t index) const { return m_levels[index].mesh; }
    const MultiresLevel& levelData(std::size_t index) const { return m_levels[index]; }

    // False while the level waits to be re-smoothed after an edit below it.
    bool isCurrent(std::size_t index) const { return index <= m_currentThrough; }

    // The level's element counts. For a base whose edges are not known yet this counts
    // them (uniqueEdges), each time, until a level has been built on it.
    LevelCounts counts(std::size_t index) const;

    // What adding one more level on top would cost (memory_estimate.h).
    MemoryEstimate estimateNextLevel() const { return cre::estimateNextLevel(counts(highestLevel())); }
    // Bytes of RAM every level's arrays hold now (vector capacities, not sizes).
    uint64_t allocatedBytes() const;
    // Whether a level may be added under `budget`: the RAM held now plus the new
    // level's and the build's transient RAM, and the new level's GPU memory.
    bool fitsBudget(const MemoryBudget& budget, MemoryEstimate* estimate = nullptr) const;

    // Adds a level on top (MUDBOX_PARITY §7 Shift+D) and makes it active, after
    // updating stale levels. Refused, with nothing changed, if it would exceed
    // `budget`; fails if the mesh cannot be subdivided.
    AddLevelResult addLevel(const MemoryBudget& budget = {});
    // The two halves of addLevel(), for building on a worker thread: the level above
    // the highest one, built from it (which must be current), and appending it. Adding
    // keeps the active level; setActiveLevel() then shows it.
    LevelBuild buildNextLevel() const;
    void commitLevel(MultiresLevel level);

    // MUDBOX_PARITY §7 "Delete highest level". The base cannot be deleted. If it was
    // active, the level below becomes active.
    bool deleteHighestLevel();
    // Deletes every level below the active one, which becomes the base (level 0) with
    // its final positions. The levels above keep their detail. False on the base.
    bool deleteLowerLevels();

    // Makes `index` active (MUDBOX_PARITY §8 Page Up/Down), updating stale levels up to
    // it first. False if out of range or an update failed (see updateThrough).
    bool setActiveLevel(std::size_t index, std::string* error = nullptr);
    bool stepUp(std::string* error = nullptr) { return setActiveLevel(m_active + 1, error); }
    bool stepDown() { return m_active > 0 && setActiveLevel(m_active - 1); }
    // Re-smooths the stale levels up to `index`, lowest first. False if out of range
    // or OpenSubdiv failed (it cannot for topology it built itself).
    bool updateThrough(std::size_t index, std::string* error = nullptr);

    // Moves vertices of level `index` (which must be current) to `positions`, one per
    // entry of `vertices`. Above the base the offsets from the smoothed positions are
    // stored in their tangent frames. Every level above becomes stale, the active one
    // too if it is above `index`. False, with nothing changed, if a vertex is out of
    // range, the spans differ in length or the level is stale.
    bool setPositions(std::size_t index, std::span<const uint32_t> vertices, std::span<const Vec3> positions);

  private:
    // Undo (core/undo/multires_access.h) restores stored offsets, levels and staleness
    // exactly, which the editing API above cannot: it re-derives offsets from positions.
    friend class MultiresUndoAccess;

    void rebuildLevel(std::size_t index, std::string& error);

    std::vector<MultiresLevel> m_levels; // never empty: [0] is the base
    std::size_t m_active = 0;
    std::size_t m_currentThrough = 0; // levels above this one are stale
};

} // namespace cre
