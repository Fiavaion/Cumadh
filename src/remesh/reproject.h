#pragma once

// Reprojection (PRD M5 "Project multires detail from old mesh onto new remeshed base";
// ADR-024): a new base mesh becomes a multires mesh whose levels carry the old surface's
// detail, level by level, as Mudbox-style multires keeps it (ADR-008).
//
// For each new level k = 1, 2, ...: the level is built from the one below (Catmull-Clark,
// ADR-008) and each of its vertices looks for the old surface from its smoothed position
// along its frame's normal, within a search distance on both sides, taking the hit nearest
// to it: the bake's ray casting correspondence (bake/correspondence.h, ADR-016, Mudbox's
// "Closest"), so there is one way of finding a surface along a normal in Cumadh. Where the
// ray finds nothing (a fold, a thin part) the nearest point of the old surface is taken
// instead (closest_point.h) and counted. The offset to the point found is stored as the
// level's base detail in the level's tangent frame, through world space as ADR-008
// requires of anything that moves detail between meshes, and the final positions are
// levelFinal's (ADR-010), so the new mesh is a plain multires mesh: sculpting, undo,
// saving and every later rebuild treat it like any other. Each level captures what the
// level below could not, so coarse levels hold the large shapes and fine levels the
// detail, and editing a lower level later carries the detail along (D7).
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
    uint32_t levels = 0;        // 0: automatic (above)
    uint32_t maxLevels = 6;     // the most the automatic choice takes
    MemoryBudget budget;        // zero: no limit
    uint64_t heldElsewhere = 0; // RAM the budget must also cover (the old mesh, the history)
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
    uint64_t nearestFallbacks = 0; // of which the ray found no surface
};

// The levels the automatic choice takes for a base of `baseFaces` faces over a surface of
// `sourceQuads` quad-equivalent faces, at most `maxLevels`.
uint32_t automaticLevels(uint64_t baseFaces, uint64_t sourceQuads, uint32_t maxLevels);
// A surface's faces counted as quads (a triangle half a quad, an n-gon n - 2 halves).
uint64_t quadEquivalent(const Mesh& mesh);

// Builds the multires mesh (see above). `progress` runs from 0 to 1.
ReprojectResult reproject(Mesh base, const Mesh& source, const ReprojectSettings& settings,
                          const RemeshControl& control);

} // namespace cumadh::remesh
