#pragma once

// A dab and its mirror copy: the stroke engine's path while symmetry is on
// (sculpt/symmetry.h for the modes; ARCHITECTURE §3 "Symmetry duplicates dabs (axis
// mirror) or vertex sets (topological)"; ADR-012).
//
// Per dab:
//   primary   as StrokeEngine::applyDab without symmetry: ray cast, radius, gather (or
//             the latched set and its normal), weights, dab region (normal, position,
//             neighbour means, vertex normals), the plane (locked at the copy's first
//             dab for locksPlane() brushes), the stroke direction, the brush's proposed
//             positions
//   mirror    World / Local / Tangent: a second WorldDab at the mirrored centre with the
//             same radius, strength and invert and mirrored vectors, which gathers (or
//             latches), weighs and runs the brush on its own side. Topological: the
//             primary's vertex set through the map, each moved by its partner's
//             displacement carried into the mirror frame.
//   combine   the straddle rule of symmetry.h: while the copies overlap each brings
//             1 / (1 + overlap) of its move (overlapOf), and a vertex both reach takes
//             the sum, at most as far as one full-strength dab
//   write     one StrokeRecorder::recordBefore and one MultiresMesh::setPositions for
//             the union, so a symmetric stroke is one undo entry with both sides in it.
// Both copies read the positions from before the dab, so the order of the two does
// not matter.
//
// Every WorldDab field is either recomputed on the mirror copy's own side (averageNormal,
// averagePosition, planeOrigin, planeNormal, and strokeDirection's projection) or
// carried across with mirrorVector (viewDirection, grabOffset, the screen travel behind
// strokeDirection). A new WorldDab vector must be given one of the two here, or its
// mirror copy will point the wrong way. Engine-level brush behaviour (Spray's scatter,
// Imprint's single press) happens before a dab gets here, so each scattered dab or the
// one imprint is mirrored as a whole.

#include "core/bvh/level_bvh.h"
#include "core/math/vec.h"
#include "core/mesh/raycast.h"
#include "core/scene/camera.h"
#include "sculpt/frozen_filter.h"
#include "sculpt/ops/brush_op.h"
#include "sculpt/symmetry.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cumadh {
class MultiresMesh;
class StrokeRecorder;
struct MirrorMap;
} // namespace cumadh

namespace cumadh::sculpt {

class DabAlpha;
class DabRegion;
struct Dab;
struct FalloffLut;

// What the engine lends the symmetric path for a dab.
struct DabContext {
    MultiresMesh& mesh;
    std::size_t level;
    const BrushOp& op;
    const FalloffLut& falloff;
    DabRegion& region;
    StrokeRecorder& recorder;
    const Camera& camera;
    Vec2 viewport;
    bool invert;
    uint32_t layer; // the offsets the stroke writes (kBaseDetail or a layer id)
    // The stamp and stencil factors (dab_alpha.h), or null when neither is in use. The
    // mirror copy takes the primary's stamp carried across with mirrorVector (the mirror
    // image, the same random draws); the stencil is looked up at each vertex's own pixel
    // in every mode. World, Local and Tangent copies weigh their own vertices. A
    // topological partner moves by its source's displacement before the stencil (the
    // brush run a second time on the weights without it) times the stencil at the
    // partner's own pixel, so a partner under white moves even where its source lies
    // under black, as a World copy would.
    DabAlpha* alpha = nullptr;
};

class SymmetricDabs {
  public:
    explicit SymmetricDabs(StrokeSymmetry symmetry) : m_symmetry(std::move(symmetry)) {}

    // At the stroke's start, on its level: Tangent and Topological resolve the level's
    // topological map (built on first use). False, with `error`, if the mode cannot
    // mirror on this mesh; the stroke then runs without symmetry.
    bool begin(const MultiresMesh& mesh, std::size_t level, std::string& error);

    // Applies one dab and its mirror copy. Returns the vertices moved (0: nothing, e.g.
    // off the surface); `mirrored` is set if the mirror copy moved any.
    std::size_t apply(DabContext& context, const Dab& dab, bool& mirrored);

  private:
    // One copy of the dab.
    struct Copy {
        WorldDab world;
        bool present = false;
        std::vector<uint32_t> vertices;
        std::vector<float> weights;
        std::vector<Vec3> latched;  // latching brushes: positions when latched
        Vec3 latchedNormal;         // latching brushes: the latched set's average normal
        std::vector<Vec3> proposed; // this dab's new positions, parallel to `vertices`
        // locksPlane() brushes: the plane of this copy's first dab.
        bool planeLocked = false;
        Vec3 lockedOrigin;
        Vec3 lockedNormal;
        // Topological: the primary's index of each vertex's partner.
        std::vector<uint32_t> source;
        // Topological with a stencil (carriesStencil): on the primary, each weight before
        // the stencil and the brush's positions from those weights; on the mirror copy,
        // the stencil at each partner's own pixel.
        std::vector<float> beforeStencil;
        std::vector<Vec3> proposedBeforeStencil;
        std::vector<float> stencil;
    };
    // The hit triangle's tangent frame and its mirror (Tangent, Topological): carries a
    // vector from one side to the other, flipping the side axis.
    struct FramePair {
        std::array<Vec3, 3> from{};
        std::array<Vec3, 3> to{};
        bool valid = false;
    };

    bool mirrorsDabs() const;
    // Topological partners take their own pixel's stencil value (DabContext::alpha).
    bool carriesStencil(const DabContext& context) const;
    Vec3 mirrorVector(Vec3 v) const;
    FramePair framesFor(const MultiresMesh& mesh, std::size_t level, const RayHit& hit,
                        Vec3* mirrorCentre) const;
    void gatherInto(DabContext& context, Copy& copy, Vec3 centre, float radius, float strength, bool latch);
    // `travel`: the dab's screen direction of travel in world units on this copy's side.
    void runBrush(DabContext& context, Copy& copy, Vec3 travel);
    void mirrorVertexSet(DabContext& context, bool latchNow);
    // The brush's stroke cross-section from its falloff (m_section), and from it how much two
    // copies of a dab of `radius` at these centres overlap (the straddle rule, symmetry.h).
    void measureSection(const FalloffLut& falloff);
    float overlapOf(Vec3 centre, Vec3 mirrorCentre, float radius) const;
    std::size_t combineAndWrite(DabContext& context, bool& mirrored);
    // Multiplies `copy`'s weights by the stamp and stencil (DabContext::alpha): the
    // primary places the stamp for its dab (stroke direction `direction`, zero when
    // latching); the mirror copy, which runs after it, mirrors that placement.
    void applyAlpha(DabContext& context, Copy& copy, Vec3 normal, Vec3 direction);

    StrokeSymmetry m_symmetry;
    const MirrorMap* m_map = nullptr; // Tangent, Topological: the level's map

    Copy m_primary;
    Copy m_mirror;
    FramePair m_frames;
    bool m_latched = false;
    // How much the two copies overlap (overlapOf: 0 apart, 1 one dab on the mirror), taken at
    // each gather (latching brushes: at the latch).
    float m_overlap = 0.0f;
    std::vector<float> m_section; // the stroke cross-section H over 0 to 1 radius
    float m_sectionPeak = 0.0f;
    Vec3 m_anchor;
    Vec3 m_mirrorAnchor;

    std::vector<GatherHit> m_gathered;
    std::vector<uint64_t> m_order; // (vertex << 32) | (copy << 31) | index, sorted
    std::vector<uint32_t> m_vertices;
    std::vector<Vec3> m_positions;
    std::vector<float> m_weights; // of the copy each combined position came from
    WriteFilter m_written;        // the part of the combined write that may move
};

} // namespace cumadh::sculpt
