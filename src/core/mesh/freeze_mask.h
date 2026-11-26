#pragma once

// Whole-level freeze operations (MUDBOX_PARITY §7 "Freeze: paintable mask; ... invert,
// clear, freeze border of level, freeze by curvature (should)"; PRD M3 "Freeze (mask)
// painting, invert, clear, freeze by curvature/level border"; ADR-014).
//
// The mask is Mesh::freeze: one value per vertex in [0, 1], empty when nothing is
// frozen. Each function here is pure: it returns the level's new mask, one value per
// vertex, and the undo commands (core/undo/freeze_commands.h) write it, so every
// operation is undoable. Painting is the Freeze brush's (sculpt/freeze_stroke.h).
//
// "Freeze by curvature" and "Freeze border" add to what is frozen (the new mask is the
// larger of the old value and the operation's): they combine with each other and with
// painting, and Clear or Undo takes them away.
//
// Curvature (relativeCurvature): the umbrella estimate of mean curvature, made
// independent of the model's size by the radius of its bounds. At vertex p with unit
// normal n (computeVertexNormals), let c be the mean of its edge neighbours (each counted
// once per face corner next to p, so a manifold vertex weighs its neighbours equally)
// and L the mean length of those edges. On a surface of mean curvature H the neighbours
// lie L^2 * H / 2 below the tangent plane, so
//
//   H ~ 2 |(c - p) . n| / L^2        relative curvature = H * R
//
// with R the largest distance of a vertex from the centre of the mesh's bounds. A
// sphere reads about 1 everywhere, a vertex as curved as a sphere a tenth of the model's
// size about 10; a flat area and an open mesh's flat border read 0. The sign (convex or
// concave) is dropped: ridges and grooves are both "curved". Vertices without faces or
// with zero-length edges read 0.
//
// Border (borderVertices): the level's mesh border, the vertices on an edge that only
// one face uses. MUDBOX_PARITY §7 says "freeze border of level" without defining it;
// Cumadh reads it as the open border of the shown level, the vertices that must not move
// to keep an open piece (a head cut at the neck, a garment) joined to what it meets. A
// closed mesh has none.

#include "core/mesh/mesh.h"

#include <cstdint>
#include <vector>

namespace cumadh {

// Mask values this close to 0 or 1 are snapped to it (snapFreeze). Painting accumulates
// (f + (1 - f) w per dab) and a vertex that is not right under a dab's centre never gets
// a weight of exactly 1, so it approaches 1 without reaching it (on the level-2 test
// sphere a stroke at Strength 100 left its best vertex at 0.999998), and a vertex just
// under 1 would still move by a sliver of the brush: frozen must mean exactly 1. Within
// a thousandth, the most such a vertex would move is a thousandth of the brush's motion,
// which nobody can see, so it counts as frozen; averaging (propagation, smoothing) also
// lands exactly on 0 or 1 where all its inputs were.
inline constexpr float kFreezeSnap = 1e-3f;

inline float snapFreeze(float value) {
    if (value >= 1.0f - kFreezeSnap) {
        return 1.0f;
    }
    return value <= kFreezeSnap ? 0.0f : value;
}

// 1 - freeze at every vertex (an empty mask inverts to all ones).
std::vector<float> invertedFreeze(const Mesh& mesh);

// The relative curvature of every vertex (above).
std::vector<float> relativeCurvature(const Mesh& mesh);
// The mask with every vertex whose relative curvature is at least `threshold` frozen
// fully, the others keeping their value.
std::vector<float> curvatureFreeze(const Mesh& mesh, float threshold);

// 1 for every vertex on the mesh's border (above), 0 elsewhere.
std::vector<uint8_t> borderVertices(const Mesh& mesh);
// The mask with every border vertex frozen fully, the others keeping their value.
std::vector<float> borderFreeze(const Mesh& mesh);

} // namespace cumadh
