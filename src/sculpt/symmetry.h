#pragma once

// Sculpt symmetry settings (MUDBOX_PARITY §3 common property "Mirror (Off/X/Y/Z/Local/
// Tangent/Topological)", §8 "X / Y / Z mirror axis toggles"; PRD M2 "Symmetry: X/Y/Z
// world, local, tangent, topological"; ARCHITECTURE §3; ADR-012).
//
// The modes, as Cré defines them (MUDBOX_PARITY names them without describing them):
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
//                 Mudbox reads that correspondence from UVs mirrored about U = 0.5; Cré
//                 reads it from topology (the same map as Topological), so UVs never
//                 matter.
//   Topological   the dab's vertex set is duplicated through the topological map
//                 (core/mesh/topological_mirror.h): each vertex's mirror moves by the
//                 same displacement carried into the mirror frame, with the same weight.
//                 No second gather: the two sides move vertex for vertex.
//
// Straddling dabs (a dab whose copy overlaps it) never apply twice: within one dab a
// vertex that both copies reach moves by the copy whose centre is nearest it (the
// primary on a tie), except a vertex on the mirror itself (on the plane, or mapped to
// itself), which takes the mean of the two, so it stays on the mirror.

#include "core/math/vec.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace cre {
class LevelMirrors;
}

namespace cre::sculpt {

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
    // A vertex this close to the plane (world units) counts as on it.
    float planeTolerance = 1e-6f;

    bool active() const { return mode != SymmetryMode::Off; }
};

} // namespace cre::sculpt
