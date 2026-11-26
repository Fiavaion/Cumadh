#pragma once

// Guide curves as the remesher sees them (PRD M5 "Guide curves painted on surface ->
// orientation-field constraints (Instant Meshes method); curve density influence";
// ADR-026). Cumadh extension, PRD M5: Mudbox has no remesher.
//
// The curves arrive as world-space polylines on the surface (core/multires/guide_curves.h
// evaluates an object's anchored curves on the source level). GuideField answers, for a
// point, the nearest curve segment within a reach: how far it is and the curve's tangent
// there. Segments are hashed into a grid of cells one reach wide (each into every cell its
// box, grown by the reach, touches), so a query reads one cell.
//
// What the remesher does with it:
//   - orientation constraints (quad_remesh.cpp): a vertex near a curve has its cross field
//     pulled along the tangent with guideWeight(distance): 1 (hard) within the band (half a
//     quad, carried up QuadriFlow's hierarchy), easing to 0 at the reach (two quads, on the
//     finest level). This is Instant Meshes' orientation constraint: the field's smoothing
//     carries it on from there, so edge loops follow the curve (Jakob et al., "Instant
//     Field-Aligned Meshes", SIGGRAPH Asia 2015, its interactive constraints; QuadriFlow
//     keeps its constraint arrays, CQ and CQw).
//   - density (remesh.cpp): with RemeshOptions::guideDensity above 1, the wanted density
//     near a curve is raised by up to that factor, with the same weight.
//
// measureGuideAlignment is the acceptance proxy of PRD M5's guide must: the mean angle
// between a quad mesh's edges near the curves and the curves' tangents, folded so that an
// edge along the curve and one across it both count as aligned (0 degrees) and a diagonal
// edge as the worst (45).

#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace cumadh::remesh {

// 1 at distances up to `band`, 0 from `reach` on, a smoothstep between.
float guideWeight(float distance, float band, float reach);

class GuideField {
  public:
    // `curves`: polylines (a curve of fewer than two points adds nothing). `reach` > 0: the
    // farthest a query looks.
    GuideField(const std::vector<std::vector<Vec3>>& curves, float reach);

    bool empty() const { return m_segments.empty(); }
    float reach() const { return m_reach; }

    struct Nearest {
        bool found = false; // a segment within the reach
        float distance = 0.0f;
        Vec3 tangent; // unit, along the nearest segment
    };
    Nearest nearest(Vec3 p) const;

  private:
    struct Segment {
        Vec3 a;
        Vec3 b;
    };
    uint64_t cellKey(int64_t x, int64_t y, int64_t z) const;
    int64_t cellOf(float coordinate) const;

    std::vector<Segment> m_segments;
    float m_reach = 0.0f;
    std::unordered_map<uint64_t, std::vector<uint32_t>> m_cells; // cell -> segments
};

struct GuideAlignment {
    std::size_t edges = 0;     // edges whose midpoints lie within the band of a curve
    double meanDegrees = 0.0;  // their mean folded angle to the curve (0 aligned, 45 diagonal)
    double alignedShare = 0.0; // the share of them within 15 degrees
};

// See above: every unique edge of `mesh` whose midpoint lies within `band` of a curve of
// `field` (band <= the field's reach).
GuideAlignment measureGuideAlignment(const Mesh& mesh, const GuideField& field, float band);

} // namespace cumadh::remesh
