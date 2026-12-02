#pragma once

// Auto UV's "few seams" charts (ADR-034; fix request C-004; PRD M5 "auto unwrap,
// protect/attract painting, seam painting"): every connected piece of the mesh becomes ONE
// chart, cut open along as few, as cheap edges as keep its stretch low, the way a dedicated
// auto-UV tool lays out a sculpt (a head opens along one seam up the back, not into eight
// charts).
//
// For each piece:
//   1. a cut that opens it into a disk: the edges a maximum-cost spanning tree of its faces
//      does not cross, less every dangling branch (Erickson and Har-Peled's cut graph),
//      plus the painted seams; a closed piece with no genus and no painted seam is opened
//      along the cheapest path between its two farthest points;
//   2. the disk flattened (flatten.h), each triangle aiming at its surface shape scaled by
//      the texel density wanted there;
//   3. while the chart is stretched, the cheapest path to the cut from the point LSCM
//      squeezes or swells most (a cone of curvature: a limb's tip), weighed by its distance
//      from the cut, is cut too and the disk flattened again, kept only if the stretch drops
//      (after Gu, Gortler and Hoppe 2002, "Geometry images").
// A piece whose chart still flips, overlaps itself or is stretched too far is left out
// (`leftOut`), for the caller to chart another way.
// "Cheapest" uses each edge's cost: its length times a multiplier the caller builds from
// protect / attract paint and the facing (unwrap.cpp), so seams go where they are wanted.
//
// Polygons stay whole (seams run along their edges only). Deterministic.

#include "core/math/vec.h"
#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace cumadh::uv {

struct FewSeamsInput {
    std::vector<uint32_t> faces;              // the faces to chart, ascending
    std::unordered_set<uint64_t> forcedSeams; // edgeKey()s that must be cut
    std::vector<float> edgeCost;              // per adjacency edge: its cost multiplier (> 0)
    std::vector<float> vertexDensity;         // per vertex: texel density factor, or empty (1)
};

struct FewSeamsCharts {
    std::vector<Vec2> vertexUvs;        // per chart vertex, in surface units times density
    std::vector<uint32_t> vertexChart;  // per chart vertex
    std::vector<uint32_t> cornerVertex; // per base corner: its chart vertex, or kNoChart
    std::vector<uint32_t> faceChart;    // per base face: its chart, or kNoChart
    uint32_t charts = 0;
    uint32_t cutEdges = 0;         // edges cut open (painted seams included, boundaries not)
    uint32_t addedCuts = 0;        // stretch-relieving paths added in step 3
    double stretch = 0.0;          // the charts' area-weighted L2 stretch (1: none)
    std::vector<uint32_t> leftOut; // faces of pieces that could not be charted well, ascending
    std::string error;             // English; empty on success (the caller then falls back)
    bool cancelled = false;        // `progress` returned false; nothing else is set
    bool ok() const { return error.empty() && !cancelled; }
};

inline constexpr uint32_t kNoChart = 0xffffffffu;

// `progress` gets 0..1 and returns false to cancel (may be null); it is asked at least once
// per cut tried and per chart laid out.
FewSeamsCharts fewSeamCharts(const Mesh& base, const Adjacency& adjacency, const FewSeamsInput& input,
                             const std::function<bool(double)>& progress = nullptr);

} // namespace cumadh::uv
