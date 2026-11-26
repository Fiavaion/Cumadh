#pragma once

// Ambient occlusion and cavity, ray traced against the source surface (MUDBOX_PARITY §6
// "Ambient Occlusion, Cavity"; RESEARCH §3.3 "AO / cavity: hemisphere sampling per
// texel").
//
// Occluded fraction O(P, n, r): of `rays` directions drawn cosine-weighted over the
// hemisphere around the unit normal n (Malley's method: uniform points on the unit disk
// lifted onto the hemisphere), the fraction whose ray from P hits the source within
// distance r. With cosine weighting O is the occluded share of the irradiance an evenly
// lit sky would give, which is what an AO map means. Rays start a small bias off the
// surface along the geometric normal (on the side of n), so the surface's own facets do
// not occlude it.
//
// Ambient occlusion = 1 - O(S, N, maxDistance) at the source point S with its normal N:
// 1 open, 0 fully enclosed. An infinite wall at the point's edge gives 0.5; a corner of
// two walls 0.25; a wall at distance a with reach r gives 1 - (acos(k) - k sqrt(1 - k^2))
// / pi, k = a / r (the disk segment beyond k).
//
// Cavity = 0.5 + 0.5 * (O(S, -N, r) - O(S, N, r)) with a short reach r: the share of the
// outer hemisphere the surface closes within r (a crevice, concave) darkens it, the
// share of the inner hemisphere it closes (a ridge, convex: the material behind it is
// near) brightens it. Flat surfaces are exactly 0.5, concave below, convex above. On a
// sphere of radius R, O(-N) = (r / 2R)^2 (the chord 2R cos(theta) is within r) and
// O(N) = 0, so cavity = 0.5 + 0.5 (r / 2R)^2; inside a spherical bowl it mirrors.
//
// Determinism: the directions come from a Hammersley set rotated per texel sample by a
// hash of (seed, tile, texel, sample), so a texel's value does not depend on threads or
// on which texels were baked before it.

#include "bake/correspondence.h"
#include "core/math/vec.h"

#include <cstdint>

namespace cumadh::bake {

// A hash of the values that identify one texel sample, for its direction rotation.
uint64_t sampleSeed(uint64_t seed, uint32_t udim, uint32_t x, uint32_t y, uint32_t sample);

// O(point, axis, reach) as above; `faceNormal` is the geometric normal of the surface
// under `point` (flipped to `axis`'s side for the bias). `bias` is the start offset.
float occludedFraction(const SourceSurface& source, Vec3 point, Vec3 axis, Vec3 faceNormal, uint32_t rays,
                       float reach, float bias, uint64_t seed);

float ambientOcclusion(const SourceSurface& source, const SourcePoint& at, uint32_t rays, float maxDistance,
                       float bias, uint64_t seed);
float cavity(const SourceSurface& source, const SourcePoint& at, uint32_t rays, float reach, float bias,
             uint64_t seed);

} // namespace cumadh::bake
