#pragma once

// Bridges: base quads across a thin wall, and the density raised around them (remesh_piece.cpp
// solves a piece again where its attempt left some). Internal to cumadh_remesh.
//
// Thin walls QuadriFlow did not resolve (2026-12-04 hand test: the Head's ear lobe, blocky).
// On a wall thinner than a quad its integer solve can make the quads larger than its scale
// field asked (on the lobe 1.6 to 2.7 times the side asked), so one quad spans both sides of
// the wall. Such a quad is a bridge: two of its corners' nearest points on the piece face more
// than 120 degrees apart and lie behind each other (each on the far side of the other's
// surface: a wall; two walls facing each other across a narrow gap are not one, and more
// density cannot open them).
//
// Where an attempt leaves bridges, the next keeps its seed (the orientation field, and so most
// of the mesh, stays) and asks for kBridgeBoost times the density around them: fully within
// kBridgeBand quad sides of a bridge, eased out to kBridgeReach. While that leaves at most
// kBridgeProgress times the bridges before it, it goes on; when it does not (the Skull's bone,
// thinner than any quad its count allows, stayed at 160) the next attempt takes the next seed
// from the density first asked for, as it does with uniform density (which stays uniform).
// The Head starter without levels: its three attempts left 47, 28 and 23 bridges where three
// seeds left 47, 62 and 58, and its lobe came out in quads of the size asked.

#include "bake/correspondence.h"
#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <span>
#include <vector>

namespace cumadh::remesh {

inline constexpr float kBridgeCosine = -0.5f; // cos 120 degrees
inline constexpr float kBridgeBoost = 2.0f;
inline constexpr float kBridgeBand = 1.0f;
inline constexpr float kBridgeReach = 2.0f;
inline constexpr double kBridgeProgress = 0.75;

// The centres of `base`'s bridges (above) on the piece `surface` (its BVH built).
std::vector<Vec3> bridgeCentres(const Mesh& base, const bake::SourceSurface& surface);

// `density` (per vertex of `tri`; any other size is left as it is) raised around `centres`
// as above, for quads `side` wide.
void raiseDensity(std::vector<float>& density, const Mesh& tri, std::span<const Vec3> centres, float side);

} // namespace cumadh::remesh
