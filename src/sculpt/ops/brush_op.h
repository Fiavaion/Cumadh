#pragma once

// Brush operators (ARCHITECTURE §4; MUDBOX_PARITY §3 "Sculpt tools").
//
// An operator turns one dab into new positions for the vertices under it. It only
// computes: the stroke engine (stroke_engine.h) finds the vertices (BVH ray cast and
// gather), weighs them (falloff x strength x (1 - freeze)), records their old values for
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
#include <memory>
#include <span>
#include <string_view>

namespace cre {
struct Mesh;
}

namespace cre::sculpt {

enum class BrushKind : uint8_t { Sculpt, Smooth, Grab };
inline constexpr std::size_t kBrushKindCount = 3;

// Stable id for files and hotkey names ("sculpt", "smooth", "grab").
std::string_view brushId(BrushKind kind);
// The brush's §3 default parameters (Size, Strength, falloff, spacing).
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
    // Latching brushes (Grab): how far the cursor has moved, in world units in the view
    // plane through the point the stroke latched on.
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

    // Writes the new position of every input vertex to `positions` (same length).
    virtual void apply(const BrushInput& input, std::span<Vec3> positions) const = 0;
};

std::unique_ptr<BrushOp> makeBrushOp(BrushKind kind);

} // namespace cre::sculpt
