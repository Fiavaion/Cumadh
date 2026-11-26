#pragma once

// Sculpt symmetry settings (MUDBOX_PARITY §3 common property "Mirror (Off/X/Y/Z/Local/
// Tangent/Topological)", §8 "X / Y / Z mirror axis toggles"; PRD M2 "Symmetry: X/Y/Z
// world, local, tangent, topological"; ARCHITECTURE §3; ADR-012).
//
// The modes, as Cumadh defines them (MUDBOX_PARITY names them without describing them):
//
//   World X/Y/Z   each dab is duplicated by reflecting its hit point, radius and
//                 directions across the plane through the world origin normal to the
//                 axis; the copy gathers, weighs and runs the brush on its own side.
//   Local X/Y/Z   the same, across the object's own plane. Objects have no transforms
//                 yet (import bakes them), so the plane goes through the centre of the
//                 object's bounds, taken once when the mode is chosen (so a stroke that
//                 grows one side does not move the plane). When object transforms
//                 arrive, the caller will pass the object's pivot and axis instead:
//                 MirrorPlane is all the stroke engine sees.
//   Tangent       the dab is duplicated through the surface: its hit point is carried
//                 to the mirror triangle (the topological mirror of the hit triangle's
//                 vertices, same barycentric weights), where the copy gathers by radius
//                 and runs the brush with its own region; vectors (Grab's pull, the view
//                 direction) are carried from the hit triangle's tangent frame to the
//                 mirror triangle's with the side axis flipped. It follows a posed model
//                 (halves no longer mirrored in space), as Mudbox's tangent mirror does.
//                 Mudbox reads that correspondence from UVs mirrored about U = 0.5; Cumadh
//                 reads it from topology (the same map as Topological), so UVs never
//                 matter.
//   Topological   the dab's vertex set is duplicated through the topological map
//                 (core/mesh/topological_mirror.h): each vertex's mirror moves by the
//                 same displacement carried into the mirror frame, with the same weight.
//                 No second gather: the two sides move vertex for vertex.
//
// Straddling dabs (a dab whose copy overlaps it) share the dab between them, so a stroke
// near the mirror makes one smooth, symmetric ridge with no seam along the mirror, as high
// as the stroke alone, and a dab on the mirror is applied once, not twice: while the copies
// overlap, each brings 1 / (1 + overlap) of its move, and a vertex both reach takes the sum
// of the two, at most as far as one full-strength dab moves it. The overlap comes from the
// brush's stroke cross-section H (its falloff summed along a line): 2 H(d) / H(0) - 1 for
// copies d from the mirror, clamped to [0, 1] (1 on the mirror; 0 once each copy's stroke
// is down to half its height there). Until 2026-10 the nearer copy alone moved such a
// vertex, which left a groove along the mirror under a large brush just off it (QA 2026-10;
// ADR-012 amendment).

#include "core/math/vec.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace cumadh {
class LevelMirrors;
}

namespace cumadh::sculpt {

enum class SymmetryMode : uint8_t { Off, World, Local, Tangent, Topological };
enum class SymmetryAxis : uint8_t { X, Y, Z };

// Stable ids for files and settings ("off", "world", "local", "tangent", "topological";
// "x", "y", "z").
std::string_view symmetryModeId(SymmetryMode mode);
std::optional<SymmetryMode> symmetryModeFromId(std::string_view id);
std::string_view symmetryAxisId(SymmetryAxis axis);
std::optional<SymmetryAxis> symmetryAxisFromId(std::string_view id);

// A mirror plane normal to a coordinate axis.
struct MirrorPlane {
    Vec3 point; // any point on the plane
    SymmetryAxis axis = SymmetryAxis::X;

    float signedDistance(Vec3 p) const;
    // Mirror images. With the plane through the origin a reflection only negates one
    // coordinate, which is exact in floating point.
    Vec3 reflect(Vec3 p) const;
    Vec3 reflectVector(Vec3 v) const;
};

// What a stroke mirrors with (StrokeSettings::symmetry).
struct StrokeSymmetry {
    SymmetryMode mode = SymmetryMode::Off;
    MirrorPlane plane; // World, Local
    // Tangent, Topological: the object's topological mirror. Null: those modes do nothing.
    std::shared_ptr<LevelMirrors> topology = nullptr;

    bool active() const { return mode != SymmetryMode::Off; }
};

} // namespace cumadh::sculpt
