#pragma once

// What the user asks of a remesh (PRD M5 "QuadriFlow integration: target polycount,
// adaptive density, preserve sharp edges, symmetry, keep-freeze-as-boundary", "Guide curves
// ... curve density influence"; ADR-024, ADR-026).
// Cré extension, PRD M5: Mudbox has no remesher, so no MUDBOX_PARITY section applies.

#include "core/math/vec.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

namespace cre::remesh {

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

struct RemeshOptions {
    // Quads wanted in the new base mesh (QuadriFlow's target face count). The result
    // lands near it, not on it.
    uint32_t targetFaces = 20000;
    // Smaller quads where the surface curves more (QuadriFlow's adaptive scale).
    bool adaptiveDensity = false;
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
    // Subdivision levels rebuilt on the new base by reprojection; 0: as many as it takes
    // for the top level to have at least the source level's faces (reproject.h).
    uint32_t levels = 0;
    // QuadriFlow's random seed: the same input, options and seed give the same mesh.
    uint32_t seed = 0;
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

} // namespace cre::remesh
