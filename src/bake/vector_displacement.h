#pragma once

// Vector displacement map spaces (MUDBOX_PARITY §6 "Vector displacement spaces: Absolute
// Tangent (default), Tangent (relative), Object, World"; PRD M4 must "applied in Blender
// (Cycles) and Maya (Arnold) with absolute-tangent settings, reproduces the high-res
// surface within 0.5 %"; PRD §9 risk "vector displacement correctness"; ADR-017).
//
// A vector displacement map stores, per texel, the vector d from the target surface
// point P (target_surface.h: the smoothed, subdivided low mesh) to its corresponding
// source point S (correspondence.h): d = S - P, in object space, 32-bit float, no
// midpoint and scale 1 (so a renderer's midlevel is 0 and its scale 1). What differs
// between the spaces is only the basis d is written in:
//
// Absolute Tangent (default). Mudbox: "the coordinate space on a face is defined by the
// normal, tangent and binormal, which are orthogonalized and normalized relative to each
// other" (Mudbox Help, "Vector Displacement Map Extraction options"). With the target's
// interpolated MikkTSpace frame (tangent_space.h: vN, vT, sign) at the texel:
//     N = normalize(vN)
//     T = normalize(vT - N dot(N, vT))     (Gram-Schmidt; vT is already almost unit and
//                                            orthogonal, MikkTSpace makes it so per corner)
//     B = sign * cross(N, T)
//     R = dot(d, T),  G = dot(d, N),  B = dot(d, B)
// The channel order (red along the tangent, green along the normal, blue along the
// bitangent) is the one Mudbox writes and the one renderers read:
//   - Blender Cycles, Vector Displacement node, space Tangent (intern/cycles/kernel/svm/
//     displace.h, svm_node_vector_displacement): dP = (color - midlevel) * scale, then
//     dP = tangent * dP.x + normal * dP.y + bitangent * dP.z, with normal = the shading
//     normal sd->N (unit, interpolated vertex normals), tangent = the UV map's
//     interpolated MikkTSpace tangent attribute (unnormalised), bitangent =
//     sign * safe_normalize(cross(normal, tangent)). Set midlevel 0, scale 1.
//   - Arnold, vector_map shader feeding the displacement: input in tangent space
//     (tangent_space on), order "XZY" (red to X = tangent, blue to Y = bitangent, green
//     to Z = normal; Arnold's documented setting for Mudbox maps), color_to_signed off
//     for float maps, tangent and normal unconnected (dPdu and the shading normal).
//   Decoding with exactly Cycles' frame (decodeCyclesTangent) differs from our
//   orthonormal frame only by vT's tiny normal component and length error, which tests
//   bound; tools/vdm_validate.py measures the real thing.
//
// Tangent (relative). Mudbox: "Defines the coordinate space on a face using the normal,
// tangent, and the binormal ... stores displacement vectors so that you can apply the
// vector displacement map image at any scale to any random surface" and "Do not use
// Relative Tangent if you are extracting a vector displacement map for use outside of
// Mudbox". Mudbox does not publish the frame, so Cumadh defines it as the scale-relative
// UV frame of the target triangle, with the same channel order:
//     U = dP/du, V = dP/dv                  (the triangle's UV derivatives, world units
//                                            per UV unit: they grow with the surface)
//     s = sqrt(|cross(U, V)|)               (world length per UV unit)
//     d = R * U + G * s N + B * V           (solved for R, G, B)
// Scaling a surface scales U, V and s together, so the same map gives proportionally
// scaled detail: what a stamp or stencil needs. For Cumadh's own use (Displacement Map ->
// Sculpt Layer, MUDBOX_PARITY §6); not for renderers.
//
// Object. R, G, B = d in the target mesh's own coordinates (Cycles space Object, Arnold
// vector displacement without vector_map: object space).
//
// World. R, G, B = objectToWorld (the linear part of the object's transform) applied to
// d. Cumadh's meshes are in object space; the caller passes the object's transform.

#include "bake/target_surface.h"
#include "core/math/vec.h"

#include <array>
#include <cstdint>

namespace cumadh::bake {

enum class VectorSpace : uint8_t { AbsoluteTangent, RelativeTangent, Object, World };

// Row-major 3 x 3 matrix (the linear part of an object's transform).
using Mat3 = std::array<float, 9>;
inline constexpr Mat3 kIdentity3{1, 0, 0, 0, 1, 0, 0, 0, 1};
inline Vec3 apply(const Mat3& m, Vec3 v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z};
}

// The orthonormal frame of Absolute Tangent space.
struct OrthonormalFrame {
    Vec3 tangent;
    Vec3 normal;
    Vec3 bitangent;
};
OrthonormalFrame absoluteTangentFrame(const InterpolatedFrame& frame);

// The texel value for displacement `d` (object space) at `sample`.
Vec3 encodeVectorDisplacement(VectorSpace space, Vec3 d, const TargetSample& sample,
                              const Mat3& objectToWorld);
// Its inverse: the object-space displacement a texel value means at `sample`.
Vec3 decodeVectorDisplacement(VectorSpace space, Vec3 value, const TargetSample& sample,
                              const Mat3& objectToWorld);
// What Cycles' Vector Displacement node (space Tangent, midlevel 0, scale 1) displaces
// by for texel value `value`, with exactly its frame (see above): a reference applier.
Vec3 decodeCyclesTangent(Vec3 value, const InterpolatedFrame& frame);

} // namespace cumadh::bake
