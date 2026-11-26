#pragma once

// Symmetry unwrap's split of a mesh into the half that is unwrapped and the half that
// copies it mirrored (PRD M5 "symmetry unwrap", must "symmetric halves mirrored when
// symmetry is on"; ADR-025, which reuses ADR-012's topological mirror).
//
// The mirror is found from topology (core/mesh/topological_mirror.h, seeded by a centre
// edge detected on the chosen axis's plane), so it holds for posed models and for vertex
// numbering that is not symmetric. Faces are flooded into connected groups without
// crossing the centre line (edges whose two ends are their own mirrors). Of a group and
// its mirror image, the one lying more on the axis's positive side is unwrapped, and every
// face of the other copies its mirror face's UVs, reflected. A group that is its own mirror
// image (faces straddling the centre with no centre edge loop between the halves), and any
// face the mirror does not reach (a separate unmirrored piece), is unwrapped on its own.

#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cumadh::uv {

struct MirrorHalves {
    static constexpr uint32_t kUnwrapped = 0xffffffffu;

    // Per face: kUnwrapped, or the face whose UVs it copies, mirrored...
    std::vector<uint32_t> source;
    // ...with corner j of that source face going to corner (key - j) mod n of this face.
    std::vector<uint8_t> cornerKey;
    // Per vertex: its mirror (itself on the centre line), or MirrorMap::kNone.
    std::vector<uint32_t> vertexMirror;
    uint32_t mirroredFaces = 0;
    uint32_t unpairedFaces = 0; // unwrapped without a mirror image
    std::string error;          // why no mirror was found (then nothing is mirrored)

    bool ok() const { return error.empty(); }
};

// The split of `mesh` (whose adjacency is `adjacency`) across the plane normal to `axis`
// (0, 1, 2 = X, Y, Z) through its bounds' centre.
MirrorHalves splitHalves(const Mesh& mesh, const Adjacency& adjacency, int axis);

} // namespace cumadh::uv
