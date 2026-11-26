#pragma once

// Per-vertex tangent frames of a subdivision level (PRD D7, ARCHITECTURE §2.2, ADR-008).
//
// A level's sculpted detail is stored as offsets in the frame of each vertex's
// *smoothed* position (the Catmull-Clark position computed from the level below). When
// a lower level is edited, the smoothed surface moves and turns, the frames move and
// turn with it, and the same offsets rebuild the detail on the new surface. That is
// what lets detail survive lower-level edits (MUDBOX_PARITY §7 levels).
//
// Construction, per vertex v, from the smoothed positions and the level's topology.
// Every step is fixed, so the same input always gives bit-identical frames:
//   normal     the area-weighted normal (Newell normals of the faces around v, summed
//              in face order, normalised), as computeVertexNormals does;
//   tangent    the edge from v to the vertex that follows v in the first face (lowest
//              face index) that uses v with an edge of non-zero length, projected onto
//              the plane perpendicular to the normal and normalised;
//   bitangent  cross(normal, tangent), so (tangent, bitangent, normal) is right-handed.
// Fallbacks: a vertex with no faces or a zero normal gets the world frame (X, Y, Z); a
// tangent that vanishes after projection (the edge runs along the normal) is replaced
// by the unit vector perpendicular to the normal built from the world axis the normal
// is least aligned with.
//
// Why an edge and not, say, a UV direction: every level has edges, not every mesh has
// UVs, and an edge turns rigidly with the surface around it, which is the property the
// detail needs. The frame is not smooth across vertices (neighbours pick unrelated
// edges); it does not need to be, because each offset is only ever read back in the
// frame it was written in.

#include "core/math/vec.h"

#include <span>
#include <vector>

namespace cumadh {

struct Mesh;

struct TangentFrame {
    Vec3 tangent{1, 0, 0}; // unit, perpendicular to `normal`
    Vec3 normal{0, 0, 1};  // unit

    Vec3 bitangent() const { return cross(normal, tangent); }

    // Offset in this frame (x along tangent, y along bitangent, z along normal) -> world.
    Vec3 toWorld(Vec3 local) const { return tangent * local.x + bitangent() * local.y + normal * local.z; }
    // World vector -> offset in this frame. The inverse of toWorld (the frame is orthonormal).
    Vec3 toLocal(Vec3 world) const {
        return {dot(world, tangent), dot(world, bitangent()), dot(world, normal)};
    }
};

// Writes the frames of `topology`'s vertices placed at `positions` into `frames` (both
// one per vertex; `topology.positions` is not read). Writing into the caller's array
// lets a level rebuild its frames in place, without a second copy at the peak.
void computeTangentFrames(const Mesh& topology, std::span<const Vec3> positions,
                          std::span<TangentFrame> frames);
// The same, returned as a new array.
std::vector<TangentFrame> computeTangentFrames(const Mesh& topology, std::span<const Vec3> positions);

// The two steps computeTangentFrames takes per vertex, for rebuilding the frames of
// some vertices only (partial re-smoothing, core/multires/partial_resmooth.h) with the
// same bits: start from kFrameAccumulator, add every face around the vertex in
// ascending face order (its Newell normal and the edge from the vertex to the next
// corner), then finish.
inline constexpr TangentFrame kFrameAccumulator{Vec3{}, Vec3{}};
void addFaceToFrame(TangentFrame& frame, Vec3 weightedNormal, Vec3 outgoingEdge);
void finishFrame(TangentFrame& frame);

// A unit vector perpendicular to the unit vector `normal`, built from the world axis
// `normal` is least aligned with (ties go to X, then Y).
Vec3 anyPerpendicular(Vec3 normal);

} // namespace cumadh
