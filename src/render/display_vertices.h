#pragma once

// The vertices the GPU draws a mesh with when it has UVs (ARCHITECTURE ADR-018).
//
// A mesh's UVs are per face corner (core/mesh/mesh.h): along a UV seam one vertex has
// two or more UVs, and a mirrored layout gives it two handednesses. The GPU interpolates
// per-vertex attributes, so such a vertex is drawn as several *display vertices*, one per
// distinct (UV, handedness) among its corners, as every renderer does. What is special
// here is keeping ADR-009's layout: the vertex buffers are in BVH slot order so that a
// sculpted leaf is one copy range, and a dab's patch carries slots.
//
// So display vertex s < baseCount is slot s itself (the vertex's first corner in face
// order decides its UV), and the extra display vertices of the seams follow after
// baseCount, sorted by the slot they copy (`extraSource`, ascending). The extras of any
// range of slots are therefore again one contiguous range, and a patch of slots
// [a, b) also patches extras [lower_bound(a), lower_bound(b)) with the same positions,
// normals and freeze values (extraPatch). Triangles index display vertices. The
// wireframe keeps indexing slots: seams do not double its lines.
//
// UVs depend on topology and the UV layout only. Tangents (core/mesh/tangents.h) also
// depend on the positions, but they are written by full uploads only (each level shown,
// each scene loaded): patches leave them alone, so while a level is sculpted its tangents
// are those of its last upload. The shader decodes normal maps in MikkTSpace's
// unnormalised frame without re-orthogonalising (what bakers encode against), so a
// sculpted level shows its map slightly off until it is shown again; a normal map belongs
// to the level it was baked on, which is not being sculpted (ADR-018).

#include "core/math/mat4.h"
#include "core/math/vec.h"

#include <cstdint>
#include <span>
#include <vector>

namespace cumadh {
struct Mesh;
class LevelBvh;
struct VertexPatch;
} // namespace cumadh

namespace cumadh::render {

struct DisplayVertices {
    uint32_t baseCount = 0;            // the mesh's vertices: display index s < baseCount is slot s
    std::vector<uint32_t> extraSource; // the slot each extra display vertex copies, ascending
    std::vector<uint32_t> triangles;   // three display indices per triangle (fan per face)
    std::vector<Vec2> uvs;             // per display vertex; empty for a mesh without UVs
    std::vector<Vec4> tangents;        // per display vertex (xyz unit, w handedness); empty without UVs

    uint32_t count() const { return baseCount + static_cast<uint32_t>(extraSource.size()); }
};

// The display vertices of `mesh` in `order`'s slot order (the mesh's own order when null).
// `cornerTangents` holds one tangent per corner (TangentGenerator) or is empty (handedness
// +1 everywhere, tangent (1, 0, 0)). A mesh without UVs gets no extras and no UVs or
// tangents: its triangles index slots, as triangulateFaces would.
DisplayVertices buildDisplayVertices(const Mesh& mesh, const LevelBvh* order,
                                     std::span<const Vec4> cornerTangents);

// The extras a vertex patch also moves: for each of its ranges, the run of extras whose
// source slots lie in it, with their positions, normals and freeze values taken from the
// patch (a run's data starts at `offset`).
struct ExtraPatch {
    struct Run {
        uint32_t firstExtra = 0; // index into extraSource (display index baseCount + firstExtra)
        uint32_t count = 0;
        uint32_t offset = 0;
    };
    std::vector<Run> runs;
    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<float> freeze;
};
ExtraPatch extraPatch(std::span<const uint32_t> extraSource, const VertexPatch& patch);

} // namespace cumadh::render
