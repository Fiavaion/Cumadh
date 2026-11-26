#pragma once

// Procedural meshes. The viewport benchmark (`cumadh --bench-render --bench-generate N`)
// uses them so that multi-million-polygon test meshes never have to be committed.

#include "core/mesh/mesh.h"

#include <cstdint>
#include <vector>

namespace cumadh {

// A closed all-quad torus around the Y axis: `ringSegments` around the ring (major
// circle), `tubeSegments` around the tube, so ringSegments * tubeSegments vertices and
// as many quads (twice as many triangles). Both counts must be at least 3.
// Faces wind counter-clockwise seen from outside. No adjacency is built.
Mesh makeTorus(uint32_t ringSegments, uint32_t tubeSegments, float ringRadius, float tubeRadius);

// Segment counts for a torus of at least `triangles` triangles whose quads are close
// to square (tube radius a third of the ring radius, as makeBenchmarkTorus uses).
struct TorusSegments {
    uint32_t ring = 3;
    uint32_t tube = 3;
};
TorusSegments torusSegmentsFor(uint64_t triangles);

// makeTorus(torusSegmentsFor(triangles), ring radius 1, tube radius 1/3).
Mesh makeBenchmarkTorus(uint64_t triangles);

// A cube whose six sides are each split into n x n quads, pushed out onto the unit
// sphere: 6 n^2 quads, 6 n^2 + 2 vertices, no poles and even density (a good sculpting
// base; tools/gen_test_meshes.py writes the same mesh as OBJ). n is at least 1; n = 1
// is a cube with its corners on the sphere. Faces wind counter-clockwise from outside.
Mesh makeQuadSphere(uint32_t n);

// A head for the remesher's guide-curve tests (PRD M5 "Guide curves visibly steer edge flow
// on the test head (loops around eyes/mouth)"; ADR-026): makeQuadSphere(n) with every
// vertex moved to headSurfacePoint of its direction, so it faces +Z with two eye sockets
// and a mouth pressed in and a nose standing out, 1.2 times as tall as it is wide.
// Generated, so no scanned head is committed (the procedural head of the symmetry tests,
// tests/core/mesh/mirror_test_meshes.h, has a nose but no sockets).
Mesh makeTestHead(uint32_t n);
// The test head's surface point in direction `direction` from its centre (any length).
Vec3 headSurfacePoint(Vec3 direction);
// Closed loops on the test head's surface around its right eye, left eye and mouth (the
// sockets' rims), `points` points each with the first repeated at the end.
std::vector<std::vector<Vec3>> testHeadLoops(uint32_t points);

} // namespace cumadh
