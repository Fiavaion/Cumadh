#pragma once

// Tangents for tangent-space normal maps (MUDBOX_PARITY §9 Normal channel, §10 "Normal
// Map preview"; ARCHITECTURE ADR-018).
//
// A tangent-space normal map stores normals relative to a frame at each surface point:
// the tangent T (the direction of increasing U), the bitangent B (increasing V) and the
// normal N. A map shows correctly only where the viewer rebuilds the frame exactly as the
// baker built it. The industry convention, which Blender, Maya, Substance, xNormal and
// Mudbox-era tools share, is MikkTSpace (Morten Mikkelsen): one tangent per face corner,
// T orthogonal to the vertex normal, and a sign w with B = w * cross(N, T) (w = -1 where
// the UVs are mirrored). The viewer interpolates T and w over the triangle and rebuilds B
// per pixel from the interpolated (unnormalised) N and T.
//
// The tangents come from a TangentGenerator, so the renderer does not depend on who
// computes them. The bake engine (src/bake) computes MikkTSpace itself, with the
// reference implementation; once it is part of the build it registers that generator with
// setTangentGenerator() and the viewport shows its maps with the very frames they were
// baked in. Until then the built-in generator below is used. It follows MikkTSpace's
// rules (per corner; per-triangle tangents from the UV gradient, projected onto the
// vertex normal's plane and weighted by the corner angle; corners of a vertex that share
// its UV and handedness share one tangent), but not every one of its special cases
// (degenerate-UV fallbacks, its welding of identical corners across vertices), so a map
// baked by a strict MikkTSpace baker can differ from it slightly on degenerate UVs.

#include "core/math/mat4.h"
#include "core/math/vec.h"

#include <memory>
#include <span>
#include <vector>

namespace cre {

struct Mesh;

class TangentGenerator {
  public:
    virtual ~TangentGenerator() = default;
    // One tangent per corner of `mesh` (mesh.corners.size()): xyz the unit tangent,
    // orthogonal to the corner's vertex normal, w the handedness (+1 or -1). `normals`
    // holds one unit normal per vertex. A mesh without UVs gets an empty result.
    virtual std::vector<Vec4> cornerTangents(const Mesh& mesh, std::span<const Vec3> normals) const = 0;
};

// The built-in generator (see above).
class BasicTangentGenerator final : public TangentGenerator {
  public:
    std::vector<Vec4> cornerTangents(const Mesh& mesh, std::span<const Vec3> normals) const override;
};

// The generator the renderer uses: the built-in one unless another was registered. Any
// thread may call these; the renderer asks for the generator once per upload.
std::shared_ptr<const TangentGenerator> tangentGenerator();
// Registers `generator` for later uploads; null restores the built-in one.
void setTangentGenerator(std::shared_ptr<const TangentGenerator> generator);

} // namespace cre
