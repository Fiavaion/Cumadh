#pragma once

// Polygon -> triangle conversion for display (ARCHITECTURE §2.1: "triangulated on upload").

#include <cstdint>
#include <vector>

namespace cumadh {

struct Mesh;

// Fan-triangulates every face: polygon (v0, v1, ..., vn-1) becomes triangles
// (v0, v1, v2), (v0, v2, v3), ... Winding is preserved. Faces with fewer than three
// corners produce nothing. The result is a flat index list, three per triangle, ready
// for a 32-bit GPU index buffer.
//
// A fan is exact for the convex polygons sculpting meshes are made of (triangles and
// quads). It can fold a strongly concave n-gon; display is its only use.
std::vector<uint32_t> triangulateFaces(const Mesh& mesh);

// The number of triangles triangulateFaces() will produce, without producing them.
uint64_t triangleCount(const Mesh& mesh);

} // namespace cumadh
