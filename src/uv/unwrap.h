#pragma once

// Auto UV: automatic unwrapping of a base mesh by xatlas (PRD M5 "xatlas integration: auto
// unwrap, protect/attract painting, seam painting, symmetry unwrap, packing with margin,
// UDIM distribution"; PRD D6; MUDBOX_PARITY §13: xatlas auto-UV supersedes Mudbox's Quick
// UV mapping dialog; ADR-025).
//
// unwrap() reads the base mesh (and the painted controls) and returns new UVs, one per
// corner; it changes nothing. Applying them is the Auto UV command's (uv_commands.h), one
// undoable step. It runs in two passes:
//   1. charts  xatlas segments the mesh into charts and flattens each (LSCM, its default
//              chart options), on the mesh fan-triangulated as the viewport draws it. Cumadh's
//              fork of xatlas (third_party/xatlas/FORK.md) keeps every polygon in one chart,
//              forces painted seams into the cut and adds the protect / attract costs to
//              chart growing.
//   2. pack    every chart is oriented so its texture is not mirrored, then xatlas's packer
//              places the charts in `tiles` UDIM tiles at the highest common texel density
//              that fits, `margin` texels apart at `resolution` (uv_pack.h).
// With symmetry, one half is unwrapped (uv_symmetry.h) and packed into the left half of
// each tile (its charts kept upright: packed at double width, then halved); the other half
// copies it reflected about the tile's vertical centre line, u -> 1 - u, so the two halves'
// layouts are exact mirror images and their charts never overlap.
//
// Deterministic: the same mesh, controls and options give the same UVs (xatlas's threads
// do not change its results).

#include "core/math/vec.h"
#include "core/mesh/mesh.h"
#include "core/scene/uv_controls.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cumadh::uv {

// How pass 1 makes its charts.
enum class UnwrapMethod {
    FewSeams, // one chart per piece, opened along few, cheap seams (few_seams.h, ADR-034)
    Charts,   // xatlas's charts (ADR-025): more seams, less stretch
};

struct UnwrapOptions {
    UnwrapMethod method = UnwrapMethod::FewSeams;
    // Few seams: seams cost more the more an edge faces +Z, the side the Front view looks
    // at (a model's face, by Cumadh's convention), so they go round the back.
    bool seamsOffFront = true;
    int resolution = 2048; // texels per tile side, for the margin and the packing
    int margin = 4;        // texels kept free between charts at `resolution`
    int tiles = 1;         // UDIM tiles to spread the charts over, 1001 upwards (1..100)
    // 0, 1, 2: unwrap one half and mirror it across the X, Y or Z centre plane.
    std::optional<int> symmetryAxis = std::nullopt;
    // How strongly painted protect / attract steer the seams (0 ignores them, 1 default,
    // up to 4).
    float controlStrength = 1.0f;
    // Painted density: a fully painted area gets this many times the texels per unit length
    // of an unpainted one (1 ignores the paint, up to 4); part-painted, a power between.
    float densityStrength = 2.0f;
};

// The cost a fully attracting edge adds to growing a chart across it (a fully protected
// edge subtracts it), at strength 1. Above xatlas's maxCost (2), so one attracting edge
// stops a chart where nothing else would.
inline constexpr float kControlCost = 3.0f;

struct UnwrapResult {
    std::vector<Vec2> uvs; // one per base corner; empty unless ok()
    uint32_t charts = 0;
    int tilesUsed = 0;
    uint32_t seamEdges = 0;     // painted seam edges forced into the cut (both halves)
    uint32_t mirroredFaces = 0; // faces given their mirror's UVs
    uint32_t repairedFaces = 0; // polygons xatlas split between charts, put back in one
    // Few seams: the method used (Charts when few seams could not chart the mesh, with
    // `fallback` saying why).
    UnwrapMethod method = UnwrapMethod::FewSeams;
    std::string fallback;
    uint32_t fallbackFaces = 0; // few seams: faces of pieces it could not chart well, which
                                // got xatlas's charts instead
    float texelsPerUnit = 0.0f; // texels per world unit at `resolution`, where no density
                                // is painted
    double seconds = 0.0;
    std::string error; // English, for the log; empty on success
    bool cancelled = false;

    bool ok() const { return error.empty() && !cancelled; }
};

// `progress` gets 0..1 and returns false to cancel (may be null). It may be called from
// xatlas's threads, but never twice at once.
UnwrapResult unwrap(const Mesh& base, const UvControls& controls, const UnwrapOptions& options,
                    const std::function<bool(double)>& progress = nullptr);

} // namespace cumadh::uv
