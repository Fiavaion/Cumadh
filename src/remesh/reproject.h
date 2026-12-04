#pragma once

// Reprojection (PRD M5 "Project multires detail from old mesh onto new remeshed base";
// ADR-024): a new base mesh becomes a multires mesh whose levels carry the old surface's
// detail, level by level, as Mudbox-style multires keeps it (ADR-008).
//
// For each new level k = 1, 2, ...: the level is built from the one below (Catmull-Clark,
// ADR-008) and each of its vertices finds the old surface (ADR-024 amendment "Fold-safe
// reprojection"); the offset to the point found is stored as the level's base detail in the
// level's tangent frame, through world space as ADR-008 requires of anything that moves
// detail between meshes, and the final positions are levelFinal's (ADR-010), so the new mesh
// is a plain multires mesh: sculpting, undo, saving and every later rebuild treat it like
// any other. Each level captures what the level below could not, so coarse levels hold the
// large shapes and fine levels the detail, and editing a lower level later carries the
// detail along (D7).
//
// Where a level vertex looks. Its parents (the vertex it is the child of, an edge's two
// ends, or a face's corners) found the old surface at points of their own (their final
// positions; the base's, its vertices' nearest points). The vertex looks only near them: in
// the sphere about their mean whose radius is their spread plus one of the vertex's edge
// lengths, and only at triangles facing the vertex's way (SurfaceRegion, closest_point.h).
// In that region it takes the hit of the line along its frame's normal nearest its smoothed
// position; failing that the region's point nearest it (counted, regionFallbacks); failing
// that, as a last resort, the nearest point of the whole surface (counted,
// nearestFallbacks). So a vertex cannot cross a fold, a thin wall or a lip to the far side:
// the far side faces away, and the next fold over is not where its parents were. (Before,
// each vertex took the nearest hit on either side of a line along its normal, Mudbox's
// "Closest" of the bake, ADR-016: inside an ear rim or a lip corner that was as often the
// fold's far side, and neighbours landed on opposite sides: spikes and shards.)
//
// The spike guard. After a level's points are found, an offset longer than kSpikeLength
// times its vertex's mean edge length, or kSpikeDeviation times it away from its
// neighbours' mean offset, is a spike unless the old surface has a crease sharper than 150
// degrees within kCreaseReach edge lengths of its point (the quality measure's crease,
// tests/remesh/remesh_quality.h): it is replaced by its unflagged neighbours' mean offset, at
// most kSpikeLength edges long, and counted (spikes).
//
// The fold repair (2026-12-04 hand test: the Rabbit's hind paw against its belly, the ear
// and the eye socket). Where the old surface nearly touches itself (a paw lying against the
// belly, a crevice a few level edges wide) a vertex's region holds both walls, and
// neighbours take one wall and the other: the level pleats, faces turned right round (at the
// Rabbit's paw, 83 of the 180 faces at its 90 folded edges pointed against the source's
// normal there). So after the spike guard, each face of the level whose normal points against
// the source's where its corners landed (the sum of their hit triangles' normals) has its
// corners' offsets relaxed to their neighbours' mean, the relaxed set growing by those of
// faces still turned, at most kFlipRounds rounds (counted, flipsRepaired). A crease of the
// source is left as it is: its faces each face the source's way.
//
// A model of several pieces (ADR-024 amendment "Per piece") is searched per piece: each new
// piece only on the old piece most of its base vertices are nearest to.
//
// The freeze mask is sampled at the base vertices from the old surface's nearest points
// (interpolated over the triangle), and the levels inherit it as every new level does
// (ADR-014). Positions of the base itself are not moved: they are the remesher's.
//
// Levels: as many as it takes for the top level to have at least as many faces as the old
// surface (quads, triangles counting half), at most `maxLevels`, and none that would not
// fit the memory budget (MultiresMesh::fitsBudget).

#include "core/mesh/mesh.h"
#include "core/multires/memory_estimate.h"
#include "core/multires/multires_mesh.h"
#include "remesh/remesh_options.h"

#include <cstdint>
#include <optional>
#include <string>

namespace cumadh::remesh {

struct ReprojectSettings {
    std::optional<uint32_t> levels; // unset: automatic (above); 0: none, the base alone
    uint32_t maxLevels = 6;         // the most the automatic choice takes
    MemoryBudget budget;            // zero: no limit
    uint64_t heldElsewhere = 0;     // RAM the budget must also cover (the old mesh, the history)
    // The surface size, in quads, the automatic choice matches; 0: the source's own. The
    // remesh sets the user's level here when it reprojects from a smoothed copy of it.
    uint64_t sourceQuads = 0;
};

struct ReprojectResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    std::optional<MultiresMesh> mesh; // its highest level active
    uint32_t wantedLevels = 0;
    uint32_t levels = 0;
    bool limitedByMemory = false;  // fewer levels than wanted: the next did not fit
    uint64_t samples = 0;          // level vertices projected
    uint64_t regionFallbacks = 0;  // of which the line found nothing in the region (above)
    uint64_t nearestFallbacks = 0; // ... nor the region any point: the whole surface's nearest
    uint64_t spikes = 0;           // offsets the spike guard replaced
    uint64_t flipsRepaired = 0;    // vertices the fold repair relaxed
};

// The search region's radius beyond its parents' spread, and the spike guard's limits, in
// edge lengths of the level vertex (see above). The guard's length limit is under the
// quality measure's (4 edges, tests/remesh/remesh_quality.h kSpikeOffsetRatio).
inline constexpr float kRegionSlack = 1.0f;
inline constexpr float kSpikeLength = 3.0f;
inline constexpr float kSpikeDeviation = 2.0f;
inline constexpr float kCreaseReach = 2.0f;
inline constexpr uint32_t kFlipRounds = 8;

// The levels the automatic choice takes for a base of `baseFaces` faces over a surface of
// `sourceQuads` quad-equivalent faces, at most `maxLevels`.
uint32_t automaticLevels(uint64_t baseFaces, uint64_t sourceQuads, uint32_t maxLevels);
// A surface's faces counted as quads (a triangle half a quad, an n-gon n - 2 halves).
uint64_t quadEquivalent(const Mesh& mesh);

// Builds the multires mesh (see above). `progress` runs from 0 to 1.
ReprojectResult reproject(Mesh base, const Mesh& source, const ReprojectSettings& settings,
                          const RemeshControl& control);

} // namespace cumadh::remesh
