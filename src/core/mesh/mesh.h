#pragma once

// Indexed polygon mesh (ARCHITECTURE §2.1, ADR-001).
//
// Faces are arbitrary polygons. Their vertex indices live back to back in `corners`;
// a Face records where its run starts and how long it is. A "corner" is one use of a
// vertex by one face, so per-corner data (UVs) is indexed the same way as `corners`.

#include "core/math/vec.h"
#include "core/mesh/adjacency.h"

#include <cstdint>
#include <initializer_list>
#include <span>
#include <vector>

namespace cumadh {

struct Face {
    uint32_t firstCorner = 0;
    uint32_t cornerCount = 0;

    friend bool operator==(const Face&, const Face&) = default;
};

struct Mesh {
    std::vector<Vec3> positions;
    std::vector<Face> faces;
    std::vector<uint32_t> corners; // vertex index of every face corner
    std::vector<Vec2> uvs;         // empty, or exactly one UV per corner
    Adjacency adjacency;           // valid only after rebuildAdjacency()
    // The freeze mask (MUDBOX_PARITY §7 "Freeze", ARCHITECTURE §2.3, ADR-014): empty when
    // nothing is frozen, otherwise one value per vertex in [0, 1]. Brushes move a vertex
    // by (1 - freeze) of what they would; a vertex at 1 does not move at all. On a level
    // of a multires mesh it is that level's mask (core/mesh/freeze_mask.h).
    std::vector<float> freeze{};

    uint32_t vertexCount() const { return static_cast<uint32_t>(positions.size()); }
    uint32_t faceCount() const { return static_cast<uint32_t>(faces.size()); }

    // The vertex indices of one face, in winding order.
    std::span<const uint32_t> faceVertices(uint32_t face) const {
        const Face& f = faces[face];
        return {corners.data() + f.firstCorner, f.cornerCount};
    }

    // Appends a polygon. Leaves `uvs` untouched; callers that keep UVs add them too.
    void addFace(std::span<const uint32_t> vertices);
    void addFace(std::initializer_list<uint32_t> vertices) {
        addFace(std::span<const uint32_t>(vertices.begin(), vertices.size()));
    }

    // Recomputes `adjacency`. Call after any change to `faces` or `corners`.
    void rebuildAdjacency() { adjacency = buildAdjacency(*this); }
};

// Vertex v's freeze value: 0 where the mesh has no mask.
inline float freezeAt(const Mesh& mesh, uint32_t v) { return mesh.freeze.empty() ? 0.0f : mesh.freeze[v]; }

} // namespace cumadh
