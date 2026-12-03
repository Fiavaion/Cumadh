#pragma once

// A mesh's separate pieces (ADR-024 amendment "Per piece"): the connected parts of a model
// made of several closed shells, as the Skull starter's cranium, jaw and 28 teeth. The
// remesher solves each piece on its own and reprojects each from its own source piece, so a
// small piece keeps a quad count it can hold a shape with and no surface borrows a
// neighbour's (remesh.h).

#include "core/mesh/mesh.h"

#include <cstdint>
#include <span>
#include <vector>

namespace cumadh::remesh {

struct MeshPieces {
    uint32_t count = 0;
    // Per vertex, its piece (0 .. count - 1, numbered in the order of their first faces);
    // kNoPiece for a vertex no face uses.
    std::vector<uint32_t> pieceOfVertex;
    static constexpr uint32_t kNoPiece = 0xffffffffu;
};

// The pieces of `mesh`: faces sharing a vertex are in the same piece.
MeshPieces findPieces(const Mesh& mesh);

// Piece `piece`'s faces as a mesh of their own, its vertices renumbered in the order the
// faces first use them, with their freeze values (no UVs).
Mesh extractPiece(const Mesh& mesh, const MeshPieces& pieces, uint32_t piece);

// `parts` one after another as one mesh (positions, faces, and the freeze mask when any
// part has one).
Mesh joinPieces(std::span<const Mesh> parts);

// The quads each piece is given of `target` (ADR-024 amendment "Per piece"): shared by
// area, except that a piece is given at least `minimum` (a smaller one comes out of
// QuadriFlow as a blob or not at all); the rest of the target is then shared by area among
// the larger pieces. When the minimums alone exceed the target every piece gets the
// minimum, so the total can exceed the target. Every value is at least 1.
std::vector<uint32_t> pieceTargets(std::span<const double> areas, uint32_t target, uint32_t minimum);

} // namespace cumadh::remesh
