#pragma once

// Procedural meshes. The viewport benchmark (`cre --bench-render --bench-generate N`)
// uses them so that multi-million-polygon test meshes never have to be committed.

#include "core/mesh/mesh.h"

#include <cstdint>

namespace cre {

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

} // namespace cre
