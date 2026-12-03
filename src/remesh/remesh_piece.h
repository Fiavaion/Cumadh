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
    RemeshReport report; // this attempt's counts and times (addPieceTimes, addPieceCounts)
};

// Pre-coarsening, the frozen border, the density and guide constraints, QuadriFlow, its
// clean-up and the untangling for `piece` (one piece of the triangulated, cut source, or the
// whole of it) to `targetFaces` quads, its counts and times in the result's `report`.
// `control` reports into the caller's QuadriFlow share.
PieceRemesh remeshPiece(const Mesh& piece, uint32_t targetFaces, const RemeshOptions& options,
                        const RemeshControl& control);

// An attempt's report added to the run's: its times for every attempt (they are shares of
// quadSeconds, which every attempt took), its counts for the attempt kept only, so a retried
// piece's discarded attempts do not add to the folds left, the cage fit's vertices or the
// coarsened triangles.
void addPieceTimes(RemeshReport& into, const RemeshReport& attempt);
void addPieceCounts(RemeshReport& into, const RemeshReport& attempt);

} // namespace cumadh::remesh
