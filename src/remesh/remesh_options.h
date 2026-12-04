#pragma once

// What the user asks of a remesh (PRD M5 "QuadriFlow integration: target polycount,
// adaptive density, preserve sharp edges, symmetry, keep-freeze-as-boundary", "Guide curves
// ... curve density influence"; ADR-024, ADR-026).
// Cumadh extension, PRD M5: Mudbox has no remesher, so no MUDBOX_PARITY section applies.

#include "core/math/vec.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

namespace cumadh::remesh {

// A mirror plane perpendicular to a world axis: the points whose coordinate `axis` (0 = X,
// 1 = Y, 2 = Z) equals `offset`. World symmetry has offset 0; local symmetry (ADR-012)
// goes through the centre of the object's base bounds.
struct MirrorPlane {
    int axis = 0;
    float offset = 0.0f;

    float signedDistance(Vec3 p) const { return (axis == 0 ? p.x : axis == 1 ? p.y : p.z) - offset; }
    // The mirror image; exact when the plane goes through the origin (one coordinate negated).
    Vec3 reflect(Vec3 p) const {
        Vec3 r = p;
        float& c = axis == 0 ? r.x : axis == 1 ? r.y : r.z;
        c = 2.0f * offset - c;
        return r;
    }
    // `p` moved onto the plane along the axis.
    Vec3 project(Vec3 p) const {
        Vec3 r = p;
        (axis == 0 ? r.x : axis == 1 ? r.y : r.z) = offset;
        return r;
    }
};

inline constexpr std::size_t kHighestLevel = std::numeric_limits<std::size_t>::max();

// Pre-coarsening's density (ADR-024 amendment): triangles per target quad QuadriFlow is given
// at most. QuadriFlow's Initialize splits every edge longer than half a target quad's side,
// so below about 10 triangles per quad the mesh it solves on stops shrinking (2 M triangles
// to 20 k quads: 2.03 M faces solved on without pre-coarsening, 675 k at 20 per quad, 576 k
// at 10, which its splits bring up from 200 k), while the decimation's own time grows. 10 is
// that knee; docs/STATUS.md M5 has the times.
inline constexpr uint32_t kCoarseTrianglesPerQuad = 10;

struct RemeshOptions {
    // Quads wanted in the new base mesh (QuadriFlow's target face count). The result
    // lands near it, not on it.
    uint32_t targetFaces = 20000;
    // Smaller quads where the surface curves more or is thin (remesh_density.h), larger where
    // it is flat; on by default, as in the Remesh dialog (rework R4).
    bool adaptiveDensity = true;
    // Creases sharper than 60 degrees become edge loops of the new mesh.
    bool preserveSharpEdges = false;
    // Mirrored topology: one half is remeshed and mirrored, the halves welded on the plane.
    std::optional<MirrorPlane> symmetry;
    // The border between the frozen and the free part of the source level (ADR-014: faces
    // whose corners are all frozen at least halfway) becomes an edge loop of the new mesh.
    bool keepFrozenBoundary = false;
    // The level remeshed (and whose surface the detail is projected from); kHighestLevel:
    // the highest.
    std::size_t sourceLevel = kHighestLevel;
    // Subdivision levels rebuilt on the new base by reprojection. Unset: automatic, as many as
    // it takes for the top level to have at least the source level's faces (reproject.h). 0:
    // none, the new base alone, which then has the target's faces (the Remesh dialog's
    // default since the 2026-12-04 hand test: a remesh to 20 000 quads that showed a top
    // level of 300 000 faces read as the target not being kept), and its vertices stay on the
    // old surface (no cage fit, cage_fit.h: that is for a base whose levels smooth it).
    std::optional<uint32_t> levels;
    // QuadriFlow's random seed: the same input, options and seed give the same mesh.
    uint32_t seed = 0;
    // Pre-coarsening (ADR-024 amendment): a source of more than this many triangles per
    // target quad is first decimated to this many (decimate.h, its open borders and,
    // with keepFrozenBoundary, the frozen region's border kept); QuadriFlow solves on the
    // coarser surface while reprojection still samples the full source. 0: never.
    uint32_t coarseTrianglesPerQuad = kCoarseTrianglesPerQuad;
    // Guide curves (PRD M5, ADR-026): world-space polylines on the source level's surface
    // (an object's anchored curves evaluated there, core/multires/guide_curves.h). Edge loops
    // of the new mesh follow them (guide_field.h); empty: none.
    std::vector<std::vector<Vec3>> guideCurves;
    // The density wanted along the guide curves, relative to elsewhere (1: the same, at most
    // kMaxGuideDensity): "curve density" (PRD M5).
    float guideDensity = 1.0f;
    static constexpr float kMaxGuideDensity = 4.0f;
};

// Progress (0-1, from the working thread) and cancellation (read by the work between its
// steps; a cancelled remesh returns no mesh).
struct RemeshControl {
    const std::atomic<bool>* cancel = nullptr;
    std::function<void(double)> progress;

    bool cancelled() const { return cancel != nullptr && cancel->load(); }
    void report(double fraction) const {
        if (progress) {
            progress(fraction);
        }
    }
};

} // namespace cumadh::remesh
