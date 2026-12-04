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
// clean-up, the untangling and the cage fit for `piece` (one piece of the triangulated, cut
// source, or the whole of it) to `targetFaces` quads, its counts and times in the result's
// `report`. `control` reports into the caller's QuadriFlow share. `seedRetries`: a piece still
// folded is solved again with other seeds (remesh_piece.cpp); off for the finer retries of a
// piece that came out short, so the two retries do not stack.
PieceRemesh remeshPiece(const Mesh& piece, uint32_t targetFaces, const RemeshOptions& options,
                        const RemeshControl& control, bool seedRetries = true);

// One QuadriFlow attempt at a piece, as the seed retries compare them.
struct AttemptScore {
    uint64_t folds = 0; // folded edges of the fitted base
    // The largest distance, both ways, of the fitted base's limit surface from the piece.
    float distance = 0.0f;
    // Its face count within kCountTolerance of the piece's target.
    bool countOk = true;
};

// How far off the target a piece's face count may be before it is solved again with a
// corrected ask (remesh_piece.cpp), and the most the ask is scaled from the target either way.
inline constexpr double kCountTolerance = 0.03;
inline constexpr double kCountCorrection = 1.3;
// The count draws inside each QuadriFlow run (QuadRemeshInput::countDraws): at most kCountDraws,
// until its lattice gives the target within kDrawTolerance (the extracted mesh is within 0.5 %
// of that, the clean-up takes away a few more).
inline constexpr uint32_t kCountDraws = 6;
inline constexpr double kDrawTolerance = 0.025;

// How much worse one measure must be than the other's to count as clearly worse.
inline constexpr float kAttemptRatio = 1.3f;

// Whether a later attempt, `candidate`, is kept over the attempt kept so far (ADR-024 R4
// amendment): one within the count tolerance wins over one outside it; otherwise, when one lies more than
// kAttemptRatio times farther from the piece than the other, the nearer wins, unless it also has more than
// kAttemptRatio times the folds (then neither is clearly better and the kept one stays); otherwise the fewer
// folds win, then the smaller distance. Ties keep the kept attempt, so seed 0 wins them.
bool preferAttempt(const AttemptScore& candidate, const AttemptScore& kept);

// An attempt's report added to the run's: its times for every attempt (they are shares of
// quadSeconds, which every attempt took), its counts for the attempt kept only, so a retried
// piece's discarded attempts do not add to the folds left, the cage fit's vertices or the
// coarsened triangles.
void addPieceTimes(RemeshReport& into, const RemeshReport& attempt);
void addPieceCounts(RemeshReport& into, const RemeshReport& attempt);

} // namespace cumadh::remesh
