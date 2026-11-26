#pragma once

// The tangent space normal and vector displacement maps are written in (PRD M4 "normal
// map matches a reference bake ... after MikkTSpace alignment"; MUDBOX_PARITY §6 Normal
// Map (tangent), Vector Displacement "Absolute Tangent"; RESEARCH §3.3, §5 MikkTSpace).
//
// Renderers and bakers that agree on tangent space (Blender, Maya, xNormal, Substance,
// Unreal, Unity) all use Morten Mikkelsen's MikkTSpace reference code with the same
// inputs, and so does this file:
//   - per-vertex normals: the shading normals of the mesh (here, as Blender computes
//     them: face normals weighted by the face's corner angle at the vertex, summed and
//     normalised; Maya's default "angle weighted" normals are the same);
//   - triangles: every polygon fan-triangulated from its first corner, (0, 1, 2),
//     (0, 2, 3), ..., which is how Blender splits convex quads (corner_tris) and how
//     Cumadh draws (core/mesh/triangulate.h); MikkTSpace is given triangles, as Cycles
//     and Blender's baker give it;
//   - texture coordinates: the per-corner UVs as stored (u right, v up).
// MikkTSpace returns, per triangle corner, a unit tangent (orthogonal to that corner's
// vertex normal) and a sign (+1 or -1, -1 on mirrored UVs).
//
// Using the frame at a point inside a triangle follows the reference's recommended
// ("unnormalised, bitangent in the pixel shader") convention, which Blender's baker
// and Cycles' Normal Map node implement:
//   vN = the barycentric interpolation of the three corners' vertex normals,
//   vT = the interpolation of the three tangents, both left unnormalised,
//   sign = the sign of the interpolated signs, vB = sign * cross(vN, vT).
//   Decoding (the renderer): n = normalize(t.x * vT + t.y * vB + t.z * vN).
//   Encoding (the baker, its exact inverse; mikktspace.h "sampler"): with
//   r0 = cross(vB, vN), r1 = cross(vN, vT), r2 = cross(vT, vB),
//   s = dot(vT, r0) < 0 ? -1 : 1, t = normalize(s * (dot(n, r0), dot(n, r1), dot(n, r2))).
//
// Green channel conventions (MUDBOX_PARITY §6 "flip Y/normal channels toggles"):
//   OpenGL  (+Y): green grows along +bitangent, i.e. towards +v. Blender, Maya, Mudbox,
//           Substance's OpenGL preset, Unity. Cumadh's default.
//   DirectX (-Y): green grows along -bitangent. Unreal, 3ds Max, Substance's DirectX
//           preset. The same map with its green channel inverted (g -> 1 - g once
//           encoded to [0, 1]).

#include "core/math/vec.h"
#include "core/mesh/tangents.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cumadh {
struct Mesh;
}

namespace cumadh::bake {

enum class GreenChannel : uint8_t { OpenGL, DirectX };

// Per-vertex normals: core's (computeVertexNormals, face normals weighted by the corner
// angle, as Blender weighs them), which the viewport shows too, so a baked normal map
// previews as baked. A vertex of no face, or whose faces cancel, gets +Z here.
std::vector<Vec3> angleWeightedNormals(const Mesh& mesh);
std::vector<Vec3> angleWeightedNormals(const Mesh& mesh, std::span<const Vec3> positions);

// The fan triangles of `mesh` as mesh corner indices (3 per triangle; triangle i of a
// face with n corners is corners (0, i + 1, i + 2)), and the face of each triangle.
struct FanTriangles {
    std::vector<uint32_t> corners;
    std::vector<uint32_t> faces;

    uint32_t count() const { return static_cast<uint32_t>(faces.size()); }
};
FanTriangles fanTriangles(const Mesh& mesh);

// MikkTSpace per triangle corner (3 per triangle of `triangles`), from `mesh`'s
// positions, `vertexNormals` and per-corner UVs (which must exist).
struct CornerTangents {
    std::vector<Vec3> tangents; // unit
    std::vector<float> signs;   // +1 or -1
};
bool computeMikkTangents(const Mesh& mesh, std::span<const Vec3> vertexNormals, const FanTriangles& triangles,
                         CornerTangents& out, std::string& error);

// The interpolated frame at a point of a triangle, unnormalised (see above).
struct InterpolatedFrame {
    Vec3 normal;  // vN
    Vec3 tangent; // vT
    float sign = 1.0f;

    Vec3 bitangent() const { return cross(normal, tangent) * sign; } // vB
};

// Tangent space normal `t` (unit) -> unit normal in the mesh's space (the renderer's side).
Vec3 decodeTangentNormal(const InterpolatedFrame& frame, Vec3 t);
// Unit normal `n` in the mesh's space -> tangent space (the baker's side, the exact
// inverse of decodeTangentNormal). +Z (0, 0, 1) is "the surface's own normal".
Vec3 encodeTangentNormal(const InterpolatedFrame& frame, Vec3 n);

// A unit normal as a colour in [0, 1]: c = n * 0.5 + 0.5, green inverted for DirectX.
Vec3 normalToColour(Vec3 n, GreenChannel green);

// The viewport's tangents (core/mesh/tangents.h, ADR-018): MikkTSpace through
// computeMikkTangents on the mesh's fan triangles, so a map baked here shows in the lit
// viewport in the very frames it was baked in. Each mesh corner takes the tangent and sign
// of its first triangle corner (MikkTSpace gives every triangle corner of one mesh corner
// the same frame: they share position, normal and UV). The app registers it with
// setTangentGenerator at start-up. A mesh without UVs, or one MikkTSpace refuses (out of
// memory), gets no tangents.
class MikkTangentGenerator final : public TangentGenerator {
  public:
    std::vector<Vec4> cornerTangents(const Mesh& mesh, std::span<const Vec3> normals) const override;
};

} // namespace cumadh::bake
