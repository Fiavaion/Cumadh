#pragma once

// Topological symmetry: which vertex mirrors which, from the mesh's connectivity alone
// (PRD M2 "Symmetry: ... topological", should-criterion "Topological symmetry works on a
// mirrored-but-asymmetric-UV head mesh"; MUDBOX_PARITY §3 "Mirror (... Topological)";
// ARCHITECTURE §3 "Symmetry duplicates ... vertex sets (topological)"; ADR-012).
//
// Positions and UVs are never read by the map itself, so it survives posing (the two
// halves no longer mirror in space), vertex numbering that is not symmetric, and UV
// layouts that are not (an asymmetric seam, one shell per half, overlapping shells).
//
// Algorithm (the usual "topological mirror" flood):
//   seed   an edge on the centre line, (a, b). A mirror maps a to a and b to b and swaps
//          the edge's two faces f1 and f2, reversing their winding (a reflection turns
//          a surface's orientation over).
//   flood  a queue of paired faces (f, f', k): corner j of f maps to corner
//          (k - j) mod n of f' (a reversed rotation). For each paired face: map its
//          corners' vertices; for each edge j of f, pair the face across it with the face
//          across the mirrored edge of f' (edge (k - j - 1) mod n), their corner key
//          following from the shared edge's two vertices.
//   check  every vertex and face is given one partner only, faces have equal corner
//          counts, borders meet borders. Any contradiction means the seed is not on a
//          centre line of a mirror symmetry (or the mesh is not symmetric): the map fails.
// Each face is visited once, so it is O(corners). Vertices of other connected pieces
// (a separate eyeball) stay unmapped; so does everything if the map fails.
//
// Failure modes: the mesh is not topologically symmetric, the seed is not on its centre
// line, an edge has three or more faces (non-manifold) or two faces sharing an edge wind
// the same way along it (inconsistent orientation). A picked edge on another symmetry
// plane (a sphere has many) gives that plane's mirror: the pick decides.
//
// detectCentreEdge finds a seed without a pick: edges whose ends lie nearest a plane
// through the bounds' centre (only the choice of seed reads positions), tried in order
// until one gives a complete map of its piece.

#include "core/mesh/mesh.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cumadh {

struct MirrorMap {
    static constexpr uint32_t kNone = 0xffffffffu;

    // Per vertex: its mirror (itself on the centre line), or kNone if unmapped.
    std::vector<uint32_t> vertex;
    // Per face: its mirror face, or kNone, and the corner key k: corner j of the face
    // maps to corner (k - j) mod cornerCount of the mirror face.
    std::vector<uint32_t> face;
    std::vector<uint8_t> cornerKey;

    uint32_t mappedVertices = 0;
    uint32_t centreVertices = 0; // mapped to themselves

    bool empty() const { return mappedVertices == 0; }
    uint32_t mirrorOf(uint32_t v) const { return v < vertex.size() ? vertex[v] : kNone; }
};

struct MirrorResult {
    MirrorMap map;     // empty on failure
    std::string error; // why it failed (English, for logs and tests; the UI words its own)
    bool ok() const { return error.empty(); }
};

// The mirror seeded by the centre-line edge between vertices a and b.
MirrorResult buildTopologicalMirror(const Mesh& mesh, uint32_t a, uint32_t b);

// Axis 0, 1, 2 = X, Y, Z. Tries at most `maxCandidates` seed edges nearest the plane
// through the bounds' centre normal to `axis`; the first that maps its whole piece wins.
// `seed` receives the edge used.
MirrorResult detectCentreEdge(const Mesh& mesh, int axis, Edge* seed = nullptr, uint32_t maxCandidates = 24);

} // namespace cumadh
