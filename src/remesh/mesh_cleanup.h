#pragma once

// Checking and tidying a remesher's output (PRD M5 must: "output >= 98 % quads; no
// non-manifold edges"; ADR-024).

#include "core/mesh/mesh.h"

#include <cstdint>

namespace cumadh::remesh {

struct MeshStats {
    uint64_t quads = 0;
    uint64_t triangles = 0;
    uint64_t otherFaces = 0;        // fewer than 3 or more than 4 corners
    uint64_t nonManifoldEdges = 0;  // used by three faces or more
    uint64_t boundaryEdges = 0;     // used by one face
    uint64_t inconsistentEdges = 0; // two faces using it in the same direction (one is flipped)
    uint64_t unusedVertices = 0;

    uint64_t faces() const { return quads + triangles + otherFaces; }
    // The share of faces that are quads (PRD M5: at least 0.98).
    double quadFraction() const {
        return faces() == 0 ? 0.0 : static_cast<double>(quads) / static_cast<double>(faces());
    }
};

MeshStats measureMesh(const Mesh& mesh);

struct CleanupStats {
    uint64_t degenerate = 0;  // faces with fewer than three distinct corners
    uint64_t duplicates = 0;  // faces with the same vertices as an earlier face
    uint64_t nonManifold = 0; // faces removed so that no edge has three or more
    uint64_t unusedVertices = 0;
};

// Makes QuadriFlow's output a clean polygon mesh, in place:
//  * a corner repeating the one before it (cyclically) is dropped, so a quad with two
//    equal corners becomes a triangle; a face left with fewer than three corners, or with
//    a vertex twice, is removed;
//  * a face with the same vertices as an earlier one is removed;
//  * while an edge has three faces or more, the smallest face around it is removed;
//  * vertices no face uses are removed (the others keep their order).
CleanupStats cleanQuadMesh(Mesh& mesh);

} // namespace cumadh::remesh
