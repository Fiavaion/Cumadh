#pragma once

// Test meshes for the remesher (src/remesh, ADR-024), generated in code so no binary scan
// is kept in git (PRD M5 "Remesh of a 2 M-tri scan"; the source and licence of a test
// mesh are then this file, Apache-2.0 like the rest of Cumadh).

#include "core/mesh/mesh.h"

#include <cstdint>

namespace cumadh::remesh_test {

// A closed, scan-like triangle mesh of about `triangles` triangles (12 n^2 for the n
// that comes closest): a cube's faces cut into n x n cells, each split along a diagonal
// chosen at random, the grid points jittered, projected onto the unit sphere and moved
// out to scanRadius: three octaves of relief (amplitudes 0.06, 0.02 and 0.006: the broad
// shape, bumps and fine detail a sculpt or a scan has). Irregular like a scan's
// triangulation, unlike a subdivision level. Deterministic for a seed.
Mesh makeScanLikeMesh(uint64_t triangles, uint32_t seed = 1);
// The surface's radius in direction `unit` (unit length).
float scanRadius(Vec3 unit);

// The same construction with relief that is an even function of x (symmetricRadius), so
// the surface is mirror symmetric about x = 0 while its triangulation is not.
Mesh makeSymmetricMesh(uint64_t triangles, uint32_t seed = 1);
float symmetricRadius(Vec3 unit);

// The cube [-1, 1]^3, each face an n x n grid of cells split into triangles: flat faces
// meeting at 90 degrees along its twelve edges (sharp edges for the remesher to keep).
Mesh makeBoxMesh(uint32_t n);

} // namespace cumadh::remesh_test
