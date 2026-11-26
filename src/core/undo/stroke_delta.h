#pragma once

// Undo records for sculpt strokes (ARCHITECTURE §2.5, ADR-010; PRD M2 "Undo of 200
// strokes restores mesh bit-exactly").
//
// What is stored, per vertex a stroke touched on its level, is the vertex's *stored
// state* before and after the stroke: the final position on the base (level 0, which
// has no offsets), above it the tangent-frame offset the stroke wrote: the base detail
// (ADR-008) or the sculpt layer it was made on (ADR-013). Not the final
// position above the base, because the final is not what the level keeps: it is
// re-derived from the detail whenever a lower edit re-smooths the level, and turning a
// final back into an offset (frame.toLocal) does not give back the same bits. Not both,
// because with the canonical-final invariant (multires_access.h) the final above the
// base follows exactly from the detail and the level below, so storing it would only
// double the memory. Undo writes the offsets back and recomputes those finals with the
// rebuild's own expression, so the level, and every level re-smoothed from it, comes
// back bit for bit.
//
// Recording (StrokeRecorder), on the thread that runs the stroke:
//   beginStroke(level, layer) the level the stroke edits (current, normally the active
//                            one) and the offsets it writes (kBaseDetail or a layer id)
//   recordBefore(vertices)   before each dab writes; each vertex's old value is kept the
//                            first time it is seen in the stroke and ignored afterwards
//                            (a bitmap over the level's vertices, reused between strokes)
//   endStroke()              reads the new values and returns the StrokeDelta for
//                            UndoStack::push (setPositions already stored canonical
//                            finals, multires_access.h).
//
// Undo and redo show the stroke's level (make it active, re-smoothing stale levels up to
// it, as stepping to it would), write the values back and leave the levels above stale.

#include "core/math/vec.h"
#include "core/multires/sculpt_layers.h"
#include "core/undo/command.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cumadh {

class MultiresMesh;

class StrokeDelta final : public Command {
  public:
    // `vertices` ascending and unique; `before` and `after` one value per vertex.
    StrokeDelta(MultiresMesh& mesh, std::size_t level, std::vector<uint32_t> vertices,
                std::vector<Vec3> before, std::vector<Vec3> after, std::string label,
                uint32_t layer = kBaseDetail);

    std::size_t level() const { return m_level; }
    uint32_t layer() const { return m_layer; }
    const MultiresMesh* mesh() const { return m_mesh; }
    std::span<const uint32_t> vertices() const { return m_vertices; }
    std::span<const Vec3> before() const { return m_before; }
    std::span<const Vec3> after() const { return m_after; }

    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;
    // Merges with a newer stroke on the same mesh, level and layer: the union of the vertices,
    // each with its oldest before-value and newest after-value.
    std::unique_ptr<Command> coalescedWith(const Command& newer) const override;

  private:
    void write(std::span<const Vec3> values);

    MultiresMesh* m_mesh;
    std::size_t m_level;
    uint32_t m_layer;
    std::vector<uint32_t> m_vertices;
    std::vector<Vec3> m_before;
    std::vector<Vec3> m_after;
    std::string m_label;
};

class StrokeRecorder {
  public:
    explicit StrokeRecorder(MultiresMesh& mesh) : m_mesh(mesh) {}

    // Starts recording a stroke on `level` that writes `layer` (kBaseDetail: the base
    // detail). False if a stroke is already being recorded, the level does not exist or
    // is stale, or the layer refuses writes (setPositions refuses all of these).
    bool beginStroke(std::size_t level, uint32_t layer = kBaseDetail);
    // Records the stored values of `vertices` not yet recorded in this stroke. Call it
    // before each write of those vertices. Out-of-range ids are skipped (setPositions
    // refuses them).
    void recordBefore(std::span<const uint32_t> vertices);
    // Ends the stroke. Null if no vertex was recorded; otherwise the stroke's delta,
    // already applied, for UndoStack::push.
    std::unique_ptr<StrokeDelta> endStroke(std::string label = "Sculpt stroke");

    bool recording() const { return m_recording; }
    std::size_t touchedCount() const { return m_touched.size(); }

  private:
    MultiresMesh& m_mesh;
    std::size_t m_level = 0;
    uint32_t m_layer = kBaseDetail;
    bool m_recording = false;
    std::vector<uint64_t> m_seen;    // one bit per vertex of the level; all clear between strokes
    std::vector<uint32_t> m_touched; // first-seen order
    std::vector<Vec3> m_before;      // parallel to m_touched
};

} // namespace cumadh
