#pragma once

// A multiresolution mesh: a base mesh and its Catmull-Clark subdivision levels
// (ARCHITECTURE §2.2, PRD D6/D7, ADR-008; MUDBOX_PARITY §7 "Levels", §8 Page Up/Down and
// Shift+D, §11 Mesh menu "Add level, Delete level").
//
// Level 0 is the base mesh. Level k > 0 is one Catmull-Clark step above level k - 1 and
// keeps, per vertex:
//   smoothed  the subdivided position of level k - 1's final positions (subdivision.h);
//   frames    the tangent frame of `smoothed` (tangent_frame.h);
//   detail    the sculpted offset in that frame: the implicit base layer ("base detail",
//             what sculpting with no layer selected writes);
//   layers    the sculpt layer stack (sculpt_layers.h, ADR-013): more offsets in the
//             same frame, each with a name, opacity, visibility and lock;
//   final     smoothed + frame.toWorld(detail + the visible layers' offsets), summed in
//             a fixed order (levelFinal): what is drawn, picked and edited. It is the
//             level's mesh positions.
//
// Rebuild rule (ARCHITECTURE §2.2): editing level n changes its final positions, which
// makes every level above n stale. Updating a stale level k re-smooths it from level
// k - 1, recomputes its frames and re-applies its unchanged detail. Detail therefore
// survives edits below it and turns with the surface, as it does in Mudbox. Updates
// are lazy: they happen when a stale level is shown (setActiveLevel) or built on.
//
// Levels are refined one step at a time with a short-lived OpenSubdiv refiner, so
// nothing but the arrays above is kept between operations. Re-smoothing is local
// (ADR-009): an edit records the base faces owning the moved vertices, and each stale
// level recomputes only the region that edit can reach (partial_resmooth.h), bit for
// bit what a full re-smoothing gives; a region over half the base, or with non-manifold
// topology, rebuilds the level's refiner instead (seconds for tens of millions of
// faces, docs/STATUS.md M2).
//
// Spatial index (ARCHITECTURE §2.2, ADR-009): a BVH over the base faces (base_bvh.h),
// cut per level (level_bvh.h). The active level has one (except between
// deleteLowerLevels and the next prepareLevel or setActiveLevel, which build it for the
// new base); it serves picking and brush queries (raycast, gather) and numbers the
// vertices for the GPU (slots). Other levels get one when they are shown
// (setActiveLevel) or prepared for showing (prepareLevel); showing a level frees the
// others'.
//
// Threads: a MultiresMesh has one writer at a time (ARCHITECTURE §7). buildNextLevel()
// is const and may run on a worker while other threads only read; so may
// prepareLevel() for a level that is not active, since nothing else reads it. Level
// meshes and BVHs are held by shared_ptr so a render-thread upload job can keep what it
// reads alive even if the level is deleted meanwhile; they must not be written while it
// reads.
//
// Copying copies every level (a copy never shares a mesh with the original).

#include "core/bvh/level_bvh.h"
#include "core/math/ray.h"
#include "core/math/vec.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"
#include "core/mesh/raycast.h"
#include "core/multires/memory_estimate.h"
#include "core/multires/sculpt_layers.h"
#include "core/multires/tangent_frame.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cumadh {

class BaseBvh;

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
    // The level's BVH, while it is active or prepared to be (see above).
    std::shared_ptr<LevelBvh> bvh = nullptr;
    // Sculpt layers (above the base only).
    LayerStack layers{};
};

// The final position of vertex v of a level above the base, from its stored state: what
// re-smoothing, setPositions and undo all compute, so all give the same bits (ADR-010).
inline Vec3 levelFinal(const MultiresLevel& level, uint32_t v) {
    return level.smoothed[v] + level.frames[v].toWorld(layeredOffset(level.detail[v], level.layers, v));
}

// What updating stale levels has done since the mesh was made (for tests and the
// benchmark): levels re-smoothed in part or in full, and the vertices the partial
// updates recomputed.
struct ResmoothStats {
    uint32_t partialLevels = 0;
    uint32_t fullLevels = 0;
    uint64_t partialVertices = 0;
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

    // What adding one more level on top would cost (memory_estimate.h), its BVH's
    // per-base-face arrays included.
    MemoryEstimate estimateNextLevel() const;
    // Bytes of RAM every level's arrays hold now (vector capacities, not sizes).
    uint64_t allocatedBytes() const;
    // Bytes of RAM the spatial index holds now: the base BVH, the level BVHs and the
    // base adjacency partial re-smoothing uses.
    uint64_t indexBytes() const;
    // Whether a level may be added under `budget`: the RAM held now (by the levels, and
    // `heldElsewhere`: what else the budget must cover, such as the undo history, which
    // may hold a deleted level) plus the new level's (with its BVH) and the build's
    // transient RAM, and the new level's GPU memory.
    bool fitsBudget(const MemoryBudget& budget, MemoryEstimate* estimate = nullptr,
                    uint64_t heldElsewhere = 0) const;

    // Adds a level on top (MUDBOX_PARITY §7 Shift+D) and makes it active, after
    // updating stale levels. Refused, with nothing changed, if it would exceed
    // `budget`; fails if the mesh cannot be subdivided.
    AddLevelResult addLevel(const MemoryBudget& budget = {});
    // The two halves of addLevel(), for building on a worker thread: the level above
    // the highest one, built from it (which must be current), and appending it. Adding
    // keeps the active level; setActiveLevel() then shows it. `withBvh` also builds the
    // new level's BVH (what showing it needs), so that appending and showing it on
    // another thread is quick.
    LevelBuild buildNextLevel(bool withBvh = false) const;
    void commitLevel(MultiresLevel level);

    // MUDBOX_PARITY §7 "Delete highest level". The base cannot be deleted. If it was
    // active, the level below becomes active.
    bool deleteHighestLevel();
    // Deletes every level below the active one, which becomes the base (level 0) with
    // its final positions. The levels above keep their detail. False on the base. The
    // new base's BVH is left to prepareLevel(0) or setActiveLevel(0) (seconds on a dense
    // level, so a caller can build it on a worker).
    bool deleteLowerLevels();

    // Makes `index` active (MUDBOX_PARITY §8 Page Up/Down), updating stale levels up to
    // it first and building its BVH if it has none; every other level's BVH is freed.
    // False if out of range or an update failed (see updateThrough).
    bool setActiveLevel(std::size_t index, std::string* error = nullptr);
    bool stepUp(std::string* error = nullptr) { return setActiveLevel(m_active + 1, error); }
    bool stepDown() { return m_active > 0 && setActiveLevel(m_active - 1); }
    // Re-smooths the stale levels up to `index`, lowest first (in part where an edit
    // allows, see above). False if out of range or OpenSubdiv failed (it cannot for
    // topology it built itself).
    bool updateThrough(std::size_t index, std::string* error = nullptr);
    // updateThrough(index), then builds the level's BVH if it has none: what showing it
    // needs, done on a worker before the switch (ARCHITECTURE §7).
    bool prepareLevel(std::size_t index, std::string* error = nullptr);

    // Moves vertices of level `index` (which must be current) to `positions`, one per
    // entry of `vertices`. Above the base the offsets from the smoothed positions are
    // stored in their tangent frames, and the position kept is the one the offsets give
    // back (levelFinal, within an ulp or so of the one asked for), so the level's
    // positions are always a function of its smoothed positions, frames and offsets, as
    // re-smoothing recomputes them. `layer` says which offsets take the change: the base
    // detail (kBaseDetail) or a layer of the level, which must accept writes
    // (layerWriteRefusal); a layer stores the change divided by its opacity, so the
    // vertex lands where it was asked to at any opacity. The base has no layers. Every level above becomes
    // stale, the active one too if it is above `index`; the base faces owning the vertices are recorded so
    // they re-smooth locally. If the level has a BVH, the leaves owning the vertices
    // are marked dirty and the boxes refit. False, with nothing changed, if a vertex is
    // out of range, the spans differ in length, the level is stale or the layer refuses.
    bool setPositions(std::size_t index, std::span<const uint32_t> vertices, std::span<const Vec3> positions,
                      uint32_t layer = kBaseDetail);

    // Sets the freeze mask (Mesh::freeze, ADR-014) of `vertices` of level `index` to
    // `values` (one per vertex, in [0, 1]); the level's mask is allocated, all zero, on its
    // first write. Positions, offsets and staleness do not change; if the level has a
    // BVH, the leaves owning the vertices are marked dirty so the overlay is patched on
    // the GPU. Any level may be written, current or not. Called by the freeze commands
    // and the Freeze brush (core/undo/freeze_commands.h), so every change is undoable.
    // False, with nothing changed, if a vertex is out of range or the spans differ.
    bool setFreeze(std::size_t index, std::span<const uint32_t> vertices, std::span<const float> values);

    // Replaces the base's UVs (one per base corner, or empty for none) and gives every
    // level above the UVs subdivision derives from them (subdivideUvs, as adding the level
    // did), so a level's UVs are always a function of the base's (ADR-025). Positions,
    // offsets, masks and staleness do not change; the BVHs keep their order. Bumps
    // uvGeneration(). False, with nothing changed and `error` set, if `uvs` does not
    // match the base's corners or OpenSubdiv refuses a level. Called by the Auto UV command
    // (src/uv/uv_commands.h), so every change is undoable; the GPU must upload the shown
    // level again (its display vertices split at UV seams).
    bool setBaseUvs(std::vector<Vec2> uvs, std::string* error = nullptr);
    // What caches of UV-derived data (paint's UV coverage) compare to notice new UVs:
    // unique in the process to this mesh's current UVs. Every construction, copy and
    // setBaseUvs draws a fresh value from one process-wide counter, so two meshes never
    // share one (a remesh swaps in a new mesh: its UVs must not pass for the old one's).
    // A move carries the value with the UVs.
    uint64_t uvGeneration() const { return m_uvGeneration; }

    // Level `index`'s sculpt layers. Changed only by the layer commands
    // (core/undo/layer_commands.h), so that every change is undoable.
    const LayerStack& layers(std::size_t index) const { return m_levels[index].layers; }

    // ---- Spatial queries and the BVH ----
    // The nearest hit of `ray` on the active level (null without a BVH, e.g. a mesh
    // whose faces refer to vertices it does not have).
    std::optional<RayHit> raycast(const Ray& ray) const;
    // Appends the active level's vertices within `radius` of `centre` (LevelBvh::gather).
    void gather(Vec3 centre, float radius, std::vector<GatherHit>& hits) const;
    // Level `index`'s BVH, or null if it has none now.
    const LevelBvh* levelBvh(std::size_t index) const { return m_levels[index].bvh.get(); }
    LevelBvh* levelBvh(std::size_t index) { return m_levels[index].bvh.get(); }
    std::shared_ptr<const LevelBvh> sharedBvh(std::size_t index) const { return m_levels[index].bvh; }

    // Partial re-smoothing on (the default) or off, for tests and the benchmark that
    // compare it with full re-smoothing.
    void setPartialResmoothing(bool on) { m_partialResmoothing = on; }
    const ResmoothStats& resmoothStats() const { return m_resmoothStats; }

  private:
    // Undo (core/undo/multires_access.h) restores stored offsets, levels and staleness
    // exactly, which the editing API above cannot: it re-derives offsets from positions.
    friend class MultiresUndoAccess;

    void rebuildLevel(std::size_t index, std::string& error);
    // After the stored state of `vertices` of level `index` changed (setPositions, or
    // undo writing offsets back): records the edit for re-smoothing the levels above,
    // marks the BVH leaves owning the vertices dirty and refits their boxes, and makes
    // every level above stale.
    void verticesWritten(std::size_t index, std::span<const uint32_t> vertices);
    // Builds level `index`'s BVH if it has none (and the base can have one).
    void ensureBvh(std::size_t index);
    // The base faces owning `vertices` of level `index`, flagged in `faces`.
    void flagOwners(std::size_t index, std::span<const uint32_t> vertices, std::vector<uint8_t>& faces) const;
    // Level `index`'s part of every recorded edit below it, or empty if nothing below
    // it was edited.
    std::vector<uint8_t> staleRegion(std::size_t index);
    // Forgets the recorded edits once every level is current.
    void forgetEditsIfCurrent();

    std::vector<MultiresLevel> m_levels; // never empty: [0] is the base
    std::size_t m_active = 0;
    std::size_t m_currentThrough = 0; // levels above this one are stale

    std::shared_ptr<const BaseBvh> m_baseBvh;        // null if the base's corners are out of range
    std::optional<CompressedRows> m_baseVertexFaces; // made on the first partial re-smoothing
    // Per edited level: a flag per base face owning a vertex moved since the levels
    // above it were last current (empty: none).
    std::vector<std::vector<uint8_t>> m_edits;
    bool m_editsUnknown = false; // the base changed under stale levels: re-smooth them in full
    bool m_partialResmoothing = true;
    ResmoothStats m_resmoothStats;
    uint64_t m_uvGeneration = 0;
};

} // namespace cumadh
