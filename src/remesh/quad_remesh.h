#pragma once

// QuadriFlow behind a Cumadh interface (PRD D6, ADR-024): a triangle surface in, a quad mesh
// out. The one file that includes QuadriFlow's headers is quad_remesh.cpp.
//
// The steps are QuadriFlow's own (its main.cpp, which is not vendored): the mesh is
// normalised to a unit box; Initialize splits edges longer than the target allows and
// builds the field hierarchy; constraints are applied (below); then the orientation field,
// the scale, the position field and the integer index map are solved, and the quads
// extracted. Cancellation is checked between those steps, so a cancel takes effect after
// the step running (the longest, the index map, is about half the time; docs/STATUS.md M5).
//
// Constraints: per input vertex, a direction the orientation field should follow and a
// point the position field should pass through, each with a weight, set on the finest
// level of QuadriFlow's hierarchy and propagated to the coarser levels before the
// orientation field is solved. Feature edges (input edges the output must keep as edge
// loops) go to QuadriFlow's sharp-edge list. Open borders (preserveBoundary) and the frozen
// region's border (remesh.cpp) use both. Guide curves (PRD M5's Instant Meshes
// orientation constraints, ADR-026) set soft direction constraints on the finest levels.
//
// The output may hold a few triangles and degenerate faces; cleanQuadMesh
// (mesh_cleanup.h) tidies it. Calls on different threads are independent: Cumadh's changes
// removed QuadriFlow's one global state, rand() (third_party/quadriflow/README.cumadh.md).

#include "core/mesh/adjacency.h"
#include "core/mesh/mesh.h"
#include "remesh/remesh_options.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cumadh::remesh {

struct FieldConstraints {
    struct Direction {
        uint32_t vertex = 0; // of the input
        Vec3 direction;      // tangent to the surface; any length
        float weight = 1.0f; // QuadriFlow uses 1 for a hard constraint
    };
    struct Position {
        uint32_t vertex = 0;
        Vec3 position; // world space
        float weight = 1.0f;
    };
    std::vector<Direction> directions;
    std::vector<Position> positions;
    // Input edges the output keeps as edge loops (QuadriFlow's sharp edges).
    std::vector<Edge> featureEdges;
    // Guide curves (PRD M5, ADR-026; guide_field.h): world-space polylines on the surface.
    // On the finest levels of QuadriFlow's hierarchy only (quad_remesh.cpp), after the
    // constraints above are carried up, each vertex within `guideReach` of a curve has its
    // orientation pulled along it by GuideField::steer's weight (eased from 1 within
    // `guideBand` to 0 at the reach), unless a constraint above holds it at
    // least as firmly. Not carried up: QuadriFlow's propagation sums the carried weights,
    // which would turn the soft falloff hard.
    std::vector<std::vector<Vec3>> guides;
    float guideBand = 0.0f;  // world units
    float guideReach = 0.0f; // world units; > guideBand

    bool empty() const {
        return directions.empty() && positions.empty() && featureEdges.empty() && guides.empty();
    }
};

struct QuadRemeshInput {
    const Mesh* triangles = nullptr; // every face a triangle, no corner out of range
    uint32_t targetFaces = 20000;
    bool adaptive = false;
    bool preserveSharp = false;
    bool preserveBoundary = false; // open borders become edge loops, their shape kept
    // The field pulled along the surface's creases (quad_remesh.cpp steerAlongCreases); not
    // with preserveSharp, whose sharp edges QuadriFlow keeps itself.
    bool steerCreases = true;
    uint32_t seed = 0;
    FieldConstraints constraints;
    // With `adaptive`: the relative density of quads wanted at each input vertex (> 0; 2
    // asks for twice as many quads per area as 1). It becomes the target of QuadriFlow's
    // scale field (a quad's side goes as 1 / sqrt(density)), normalised over the surface so
    // the face count stays near `targetFaces`. Empty: QuadriFlow's own adaptive scale,
    // which follows the field's bending only.
    std::vector<float> density;
    // The face count (2026-12-04 hand test: the count set is the count wanted). QuadriFlow's
    // integer solve pairs up the position field's singularities (some 760 on the Hand starter
    // at 20 k quads), and each pairing adds or takes away a strip of quads: the quads it makes
    // went from 78 to 98 % of the ask from one ask to the next 100 or 700 quads away. The count
    // the solve's lattice gives is known before the mesh is extracted, within 0.5 % of it, so
    // with `countDraws` above 1 the position field and the solve run again at up to that many
    // asks (quad_remesh.cpp) until that count is within `countTolerance` of `wantedFaces`
    // (0: `targetFaces`), and the closest is extracted. The same input gives the same mesh.
    uint32_t wantedFaces = 0;
    uint32_t countDraws = 1;
    double countTolerance = 0.0;
};

struct QuadRemeshOutput {
    bool ok = false;
    bool cancelled = false;
    std::string error; // English; QuadriFlow's own failures start with "QuadriFlow: "
    Mesh mesh;         // QuadriFlow's quads as it gives them (before cleanQuadMesh)
    double seconds = 0.0;
    uint32_t draws = 0; // the integer solves run (see QuadRemeshInput::countDraws)
};

// Remeshes `input` (see above). Never throws: QuadriFlow's exceptions, out-of-memory
// included, come back as `error`.
QuadRemeshOutput quadRemesh(const QuadRemeshInput& input, const RemeshControl& control);

} // namespace cumadh::remesh
