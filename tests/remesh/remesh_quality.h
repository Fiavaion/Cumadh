#pragma once

// The remesh quality measures (docs/design/remesh-rework.md §2, slice R1), shared by the
// quality tool (tests/bench/remesh_quality.cpp) and the starters test
// (remesh_starters_test.cpp). Every distance is a percentage of the source's bounds
// diagonal, every volume change a percentage of the source's volume.
//
// The source measured against is the surface the remesh reprojects from: the user's level,
// or, when that level is coarser than the target, its Catmull-Clark smoothed copy
// (remesh.h step 2, fix request C-002; referenceSurface). A coarse level is smoothed on
// purpose, as subdividing it in the app would smooth it, so the distance, volume, spike and
// fold measures are taken against the smoothed surface (lead's decision, 2026-12-03), and the
// smoothing's own distance from the user's level is reported apart (the quality tool's F5
// column), not counted against the targets.
//
//   Distance, both ways: "out" is how far the new mesh's vertices and face centroids are
//     from the source's surface (nearest points; the centroids because reprojection puts
//     every level vertex on the source, so a shard across a fold shows only between them),
//     "back" how far the source's vertices are from the new mesh's surface; max and mean
//     of each.
//   Volume: the signed volume each mesh encloses, an open border first closed for the measure
//     by a fan of triangles from the centroid of each boundary loop (the busts' cut bottom).
//   The cage: the base mesh's smooth surface, approximated by two Catmull-Clark steps of the
//     base with no detail. Its distance and volume measure what the base alone gets right
//     (QuadriFlow's chords and Catmull-Clark's shrinkage; §2's "base level alone" row).
//   Offset spikes: a vertex of level k >= 1 whose offset from its smoothed position (level
//     k - 1's final positions smoothed by one Catmull-Clark step) is longer than
//     kSpikeOffsetRatio times the mean length of its edges at the smoothed positions.
//   Crease spikes: an edge of any level whose two faces' normals differ by more than
//     kSpikeCreaseDegrees, where the source has no such edge near: none of the source vertices
//     within kSpikeCreaseReach edge lengths of the edge midpoint's nearest source point is an
//     end of a source edge that sharp.
//   Folded edges: an edge whose two faces' normals point apart (more than 90 degrees), as
//     remesh_head_test.cpp counts them. Flipped faces: a face whose normal points against
//     the normal of the source triangle nearest its centroid. Both summed over every level
//     (the base's polygons included) and given for the top level alone. The source's own
//     folded edges are counted too (a thin wall's rim can fold in the source itself); the
//     target is no folded edge beyond them on any level (foldedBeyondSource: per level, the
//     folded edges above the source's count, summed).
//   Pieces: the base's connected pieces, which must be the source's (a lost tooth, or two
//     halves that did not weld, shows here).
//   Singularities: interior base vertices (on no boundary edge) whose valence is not 4.
//   Guides: measureGuideAlignment of the base against the curves within half a base quad
//     side (guide_field.h), and the singularities split into those within two base quad
//     sides of a curve ("near") and the rest ("far").

#include "bake/correspondence.h"
#include "core/math/vec.h"
#include "core/mesh/mesh.h"
#include "core/multires/multires_mesh.h"
#include "remesh/guide_field.h"
#include "remesh/remesh.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace cumadh::remesh_test {

inline constexpr double kSpikeOffsetRatio = 4.0;
inline constexpr double kSpikeCreaseDegrees = 150.0;
inline constexpr double kSpikeCreaseReach = 3.0;

// §2's targets.
inline constexpr double kMaxDistancePercent = 0.2;
inline constexpr double kMaxVolumePercent = 0.5;
inline constexpr double kMaxCageDistancePercent = 1.0;
inline constexpr double kMaxCageVolumePercent = 2.0;
inline constexpr double kMinQuadShare = 0.98;
inline constexpr double kMaxGuideSingularityRatio = 1.10;
inline constexpr double kMaxGuideDegrees = 10.0;

// The source a remesh is measured against, indexed once.
struct QualitySource {
    explicit QualitySource(const Mesh& surface);

    const Mesh* mesh = nullptr;
    bake::SourceSurface surface;    // its BVH, for nearest points and rays
    double diagonal = 0.0;          // of its bounds
    double volume = 0.0;            // capped (see above)
    std::vector<uint8_t> creaseEnd; // per vertex: an end of an edge sharper than the spike crease
    uint32_t pieces = 0;
    uint64_t foldedEdges = 0; // its own
};

struct Distances {
    double outMax = 0.0, outMean = 0.0;   // new -> source, % of the diagonal
    double backMax = 0.0, backMean = 0.0; // source -> new
    double max() const { return outMax > backMax ? outMax : backMax; }
};

struct LevelQuality {
    uint64_t faces = 0;
    Distances distance;
    double volumePercent = 0.0; // change against the source's
};

struct GuideQuality {
    bool measured = false;
    remesh::GuideAlignment alignment;
    uint64_t singularitiesNear = 0;
    uint64_t singularitiesFar = 0;
};

struct RemeshQuality {
    LevelQuality top;
    LevelQuality cage;
    uint32_t levels = 0;
    uint64_t offsetSpikes = 0; // over levels 1 .. top
    uint64_t creaseSpikes = 0; // over every level
    uint64_t foldedAll = 0, foldedTop = 0;
    uint64_t foldedBeyondSource = 0; // see above
    uint64_t sourceFolded = 0;       // the source's own folded edges
    uint64_t flippedAll = 0, flippedTop = 0;
    uint64_t baseFaces = 0;
    double quadShare = 0.0;
    uint64_t nonManifoldEdges = 0;
    uint64_t boundaryEdges = 0;
    uint64_t singularities = 0;
    uint32_t piecesIn = 0, piecesOut = 0;
    GuideQuality guides; // when curves were given to measure against
};

// Measures `mesh` (a remesh of `source`). `curves`, when not empty, are measured against
// (whether or not the remesh followed them).
RemeshQuality measureRemesh(const QualitySource& source, const MultiresMesh& mesh,
                            const std::vector<std::vector<Vec3>>& curves);

// The two-way distance between `mesh` and the source.
Distances measureDistances(const QualitySource& source, const Mesh& mesh);

// The §2 targets `quality` misses, one line each; empty when it meets them all. `unguided`:
// the same case without guides, for the guide row (only checked when given).
std::vector<std::string> targetFailures(const RemeshQuality& quality, const RemeshQuality* unguided,
                                        bool guided);

// Helpers, exposed for the tool and tests.
uint32_t countPieces(const Mesh& mesh);
double cappedVolume(const Mesh& mesh);

// The surface a remesh of `source` to `targetFaces` quads reprojects from (see above): the
// source, or its copy smoothed by Catmull-Clark steps as remeshSurface smooths a level coarser
// than the target. `steps` says how many (0: `source` itself, copied).
Mesh referenceSurface(const Mesh& source, uint32_t targetFaces, bool preserveSharpEdges, uint32_t& steps);

// assets/starters/<file>.obj, given Catmull-Clark levels through MultiresMesh::addLevel (as
// a user adding levels) until its top level has at least `minFaces` faces; that level's
// surface. `levelsAdded` says how many it took.
std::optional<Mesh> loadStarter(const std::string& file, uint64_t minFaces, uint32_t& levelsAdded,
                                std::string& error);

// The fixed guide-curve set of the Head and Skull starters (none for others): ellipses around
// both eyes and the mouth and a line down the centre of the face, each point projected onto
// `source` by a ray along -Z (from the front). Landmarks were read off the starters' OBJs once.
std::vector<std::vector<Vec3>> starterGuideCurves(const std::string& starter, const QualitySource& source);

} // namespace cumadh::remesh_test
