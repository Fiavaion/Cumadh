#pragma once

// Guide curves: polylines drawn on an object's surface that steer the quad remesher's edge
// flow (PRD M5 "Guide curves painted on surface -> orientation-field constraints (Instant
// Meshes method); curve density influence"; ADR-026). Cumadh extension, PRD M5: Mudbox has no
// remesher and no guide curves, so no MUDBOX_PARITY section applies.
//
// Where a point lives. A point is anchored to the base mesh, not to a level: base face
// `face`, the level-1 quad of its corner `corner` (Catmull-Clark gives a base face one child
// quad per corner) and the point's place (s, t) in that quad. So one anchor names the same
// spot of the surface on every level, survives sculpting (the point moves with the surface)
// and saves without depending on which level was shown. The child quad's own frame is its
// *roles*: (0, 0) the base corner, (1, 0) the midpoint of the edge leaving it, (1, 1) the
// face's centre, (0, 1) the midpoint of the edge arriving at it. Every level's faces follow
// from the base's (core/bvh/level_bvh.h: a level-k face's four children are consecutive,
// child j holding its parent's corner j), so an anchor is found from a hit on any level by
// walking up, and evaluated on any level by walking down; within a level face a point is
// bilinear in its corners. On the level it was drawn on a point comes back where it was
// drawn; on other levels at the same (s, t), which subdivision's smoothing moves a little
// (under a tenth of a base face on a flat mesh, mostly between the base and the levels above:
// tests/core/multires/guide_curves_test.cpp).
//
// The base the anchors belong to. Remeshing or "Delete Lower Levels" give an object a new
// base; anchors on the old one mean nothing there. GuideCurves keeps a hash of the base's
// faces (topologyHash) and its curves are used only while it matches (matches()): after a
// remesh they are not shown and not used, and undoing the remesh brings them back with
// the old base. Drawing on a new base replaces curves that no longer match.

#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace cumadh {

class MultiresMesh;

struct SurfaceAnchor {
    uint32_t face = 0;   // of the base mesh
    uint32_t corner = 0; // of that face: its level-1 child quad
    float s = 0.0f;      // in [0, 1], in the child quad's role frame (above)
    float t = 0.0f;

    friend bool operator==(const SurfaceAnchor&, const SurfaceAnchor&) = default;
};

struct GuideCurve {
    std::vector<SurfaceAnchor> points; // in drawing order; at least two

    friend bool operator==(const GuideCurve&, const GuideCurve&) = default;
};

struct GuideCurves {
    std::vector<GuideCurve> curves;
    uint64_t baseTopology = 0; // topologyHash of the base the anchors are on

    bool empty() const { return curves.empty(); }
    std::size_t pointCount() const;
    // Whether the anchors belong to `base` (see above). An empty set matches any base.
    bool matches(const Mesh& base) const;

    friend bool operator==(const GuideCurves&, const GuideCurves&) = default;
};

// FNV-1a over the base's face sizes and corners, never 0: what GuideCurves::baseTopology
// holds. Positions are not part of it (sculpting the base keeps the anchors valid).
uint64_t topologyHash(const Mesh& base);

// The anchor of a point on level `level` of `mesh`: on face `face`, in the fan triangle
// `triangle` (vertex indices, as RayHit and remesh::ClosestPoint give them) at
// `barycentric`. Nothing if the face or triangle is not the level's (a stale hit).
std::optional<SurfaceAnchor> anchorAt(const MultiresMesh& mesh, std::size_t level, uint32_t face,
                                      const std::array<uint32_t, 3>& triangle, Vec3 barycentric);

// Where `anchor` lies on level `level` of `mesh` (its current positions), and that face's
// normal (unit; zero for a degenerate face). Nothing if the anchor is out of range for the
// mesh's base.
struct AnchorPoint {
    Vec3 position;
    Vec3 normal;
};
std::optional<AnchorPoint> evaluateAnchor(const MultiresMesh& mesh, std::size_t level,
                                          const SurfaceAnchor& anchor);

// Every curve as world-space points on level `level` (anchors out of range skipped);
// nothing if the curves do not match the mesh's base.
std::vector<std::vector<Vec3>> guidePolylines(const GuideCurves& guides, const MultiresMesh& mesh,
                                              std::size_t level);

} // namespace cumadh
