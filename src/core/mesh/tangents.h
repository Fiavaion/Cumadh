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
// computes them: the bake engine's MikkTSpace (bake::MikkTangentGenerator, the reference
// implementation the maps are baked with), which the app registers at start-up with
// setTangentGenerator(). With none registered (a program that never bakes) meshes get no
// tangents and normal maps show unperturbed.

#include "core/math/mat4.h"
#include "core/math/vec.h"

#include <memory>
#include <span>
#include <vector>

namespace cumadh {

struct Mesh;

class TangentGenerator {
  public:
    virtual ~TangentGenerator() = default;
    // One tangent per corner of `mesh` (mesh.corners.size()): xyz the unit tangent,
    // orthogonal to the corner's vertex normal, w the handedness (+1 or -1). `normals`
    // holds one unit normal per vertex. A mesh without UVs gets an empty result.
    virtual std::vector<Vec4> cornerTangents(const Mesh& mesh, std::span<const Vec3> normals) const = 0;
};

// The generator the renderer uses, or null if none was registered. Any thread may call
// these; the renderer asks for the generator once per upload.
std::shared_ptr<const TangentGenerator> tangentGenerator();
// Registers `generator` for later uploads; null unregisters.
void setTangentGenerator(std::shared_ptr<const TangentGenerator> generator);

} // namespace cumadh
