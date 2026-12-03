#pragma once

// The remesh of one piece (remesh.h steps 2-4 for one piece of the source; ADR-024
// amendment "Per piece"): what remeshSurface runs per piece of a model of several, and once
// for a model of one. Internal to cumadh_remesh.

#include "core/mesh/mesh.h"
#include "remesh/remesh.h"
#include "remesh/remesh_options.h"

#include <cstdint>
#include <string>

namespace cumadh::remesh {

// `mesh`'s polygons as fan triangles, with its positions and freeze mask.
Mesh triangulated(const Mesh& mesh);

double surfaceArea(const Mesh& mesh);

// A control reporting into [from, to] of the caller's.
RemeshControl part(const RemeshControl& control, double from, double to);

struct PieceRemesh {
    Mesh base;
    double solvedArea = 0.0; // of the triangles QuadriFlow solved on
    bool cancelled = false;
    std::string error;
};

// Pre-coarsening, the frozen border, the density and guide constraints, QuadriFlow, its
// clean-up and the untangling for `piece` (one piece of the triangulated, cut source, or the
// whole of it) to `targetFaces` quads, adding to `report`'s counts. `control` reports into
// the caller's QuadriFlow share. `seedRetries`: a piece still folded is solved again with other
// seeds (remesh_piece.cpp); off for the finer retries of a piece that came out short.
PieceRemesh remeshPiece(const Mesh& piece, uint32_t targetFaces, const RemeshOptions& options,
                        RemeshReport& report, const RemeshControl& control, bool seedRetries = true);

} // namespace cumadh::remesh
