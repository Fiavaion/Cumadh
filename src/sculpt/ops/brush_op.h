#pragma once

// Brush operators (ARCHITECTURE §4; MUDBOX_PARITY §3 "Sculpt tools").
//
// An operator turns one dab into new positions for the vertices under it. It only
// computes: the stroke engine (stroke_engine.h) finds the vertices (BVH ray cast and
// gather), weighs them (falloff x strength x (1 - freeze), ADR-014), records their old values for
// undo and writes the result through MultiresMesh::setPositions, which keeps the level's
// offsets, BVH and dirty flags right. So an operator never writes the mesh, and every
// edit goes through the undo system (CLAUDE.md). ARCHITECTURE §4 sketches `apply` as
// writing a Level; returning positions instead keeps that single write path.
//
// Each operator lives in its own file under sculpt/ops/ and cites the §3 row it
// implements. `defaultBrushPreset` gives each brush its §3 default parameters.

#include "core/math/vec.h"
#include "sculpt/brush_preset.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <string_view>

namespace cumadh {
struct Mesh;
}

namespace cumadh::sculpt {

// The PRD M2 brushes, in the order of MUDBOX_PARITY §3's table (the brush picker's).
enum class BrushKind : uint8_t {
    Sculpt,
    Smooth,
    Grab,
    Pinch,
    Flatten,
    Foamy,
    Spray,
    Repeat,
    Imprint,
    Wax,
    Scrape,
    Fill,
    Knife,
    Smear,
    Bulge,
    Amplify,
    Contrast,
    Freeze
};
inline constexpr std::size_t kBrushKindCount = 18;

// Stable id for files and hotkey names ("sculpt", "smooth", "grab", ...).
std::string_view brushId(BrushKind kind);
// The brush's §3 default parameters (Size, Strength, falloff, spacing; the stamp of the
// stamp-driven Spray, Repeat and Imprint, named as in the default stamp library).
BrushPreset defaultBrushPreset(BrushKind kind);

// One dab in world space: what an operator sees of the stroke.
struct WorldDab {
    Vec3 centre;           // where the dab's ray hit the surface
    float radius = 0.0f;   // world units: the screen radius at the hit's depth
    float strength = 0.0f; // 0..1: Strength / 100, times the pressure mapping
    bool invert = false;   // §3 "Invert (Ctrl while sculpting)"
    Vec3 viewDirection;    // the camera's forward axis, unit
    // The area-weighted normal of the faces under the dab, unit (zero if they have no
    // area): §3 "Direction ... Average Normal".
    Vec3 averageNormal;
    // The area-weighted mean position of the faces under the dab (dab_region.h).
    Vec3 averagePosition;
    // Plane brushes (Flatten, Scrape, Fill, Wax, Contrast): the plane through
    // planeOrigin with unit normal planeNormal. The dab's average position and normal,
    // or the first dab's for a brush that locksPlane().
    Vec3 planeOrigin;
    Vec3 planeNormal;
    // The stroke's direction of travel at the dab, in world units: the screen direction
    // (Dab::direction) mapped through the camera's right and up axes and projected onto
    // the plane of averageNormal, unit; zero for a dab that did not move (a click).
    Vec3 strokeDirection;
    // Latching brushes (Grab, Smear): how far the cursor has moved, in world units in
    // the view plane through the point the stroke latched on. For them averageNormal is
    // that of the latched vertices, taken at the latch.
    Vec3 grabOffset;
};

// What apply() reads. All spans are parallel to `vertices`.
struct BrushInput {
    const Mesh& level;                   // the active level, positions before this dab
    std::span<const uint32_t> vertices;  // the vertices the dab moves
    std::span<const float> weights;      // falloff x strength x (1 - freeze), 0..1
    std::span<const Vec3> latched;       // latching brushes: positions at stroke start
    std::span<const Vec3> neighbourMean; // needsNeighbours(): mean of each vertex's edge neighbours
    const WorldDab& dab;
    std::span<const Vec3> vertexNormal = {}; // needsVertexNormals(): each vertex's normal, unit
};

class BrushOp {
  public:
    virtual ~BrushOp() = default;

    virtual BrushKind kind() const = 0;
    // True for brushes that take their vertices once, on the stroke's first dab, and
    // move that same set for the rest of the stroke (Grab; ARCHITECTURE §3).
    virtual bool latchesVertices() const { return false; }
    // True if apply() needs BrushInput::neighbourMean.
    virtual bool needsNeighbours() const { return false; }
    // True if apply() needs BrushInput::vertexNormal.
    virtual bool needsVertexNormals() const { return false; }
    // True if the plane of the stroke's first dab that hits is kept for the whole stroke
    // (Flatten, §3 "Plane locked at start"); false: every dab uses its own.
    virtual bool locksPlane() const { return false; }
    // True for a brush that presses once per stroke (Imprint): only the first dab that
    // hits the surface is applied.
    virtual bool pressesOnce() const { return false; }
    // Spray: each dab of the stroke is replaced by this many smaller dabs at random
    // places within its radius (StrokeEngine, seeded per stroke); 0 for other brushes.
    virtual int scatterCount() const { return 0; }
    // The weight at which the brush's move stops growing, for brushes that move a vertex by
    // t = min(1, gain x weight) of the way to a target (1 / gain); infinite for the others,
    // whose move is linear in the weight. Topological symmetry needs it to carry a source's
    // move to a partner with another freeze value (SymmetricDabs::mirrorVertexSet).
    virtual float saturationWeight() const { return std::numeric_limits<float>::infinity(); }

    // Writes the new position of every input vertex to `positions` (same length).
    virtual void apply(const BrushInput& input, std::span<Vec3> positions) const = 0;
};

std::unique_ptr<BrushOp> makeBrushOp(BrushKind kind);

} // namespace cumadh::sculpt
