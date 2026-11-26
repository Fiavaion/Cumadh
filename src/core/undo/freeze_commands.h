#pragma once

// Undo records for the freeze mask (MUDBOX_PARITY §7 "Freeze"; PRD M3; ADR-010 pattern,
// ADR-014).
//
// The mask (Mesh::freeze) is stored exactly as written, a float per vertex of a level,
// and nothing is derived from it, so an undo record is simply the values before and
// after: writing them back restores the mask bit for bit. Like a stroke, a freeze change
// shows its level first (undo and redo make it the active level, re-smoothing stale
// levels up to it as stepping there would), so the user sees what changed.
//
//   FreezeDelta         a change already applied: the vertices, before and after (the
//                       Freeze brush records one, FreezeRecorder below)
//   FreezeLevelCommand  Invert, Clear, Freeze by Curvature, Freeze Border on one level:
//                       computed on its first redo() (on the level worker; a dense level
//                       takes seconds), then kept as a delta of the vertices it changed
//
// Neither moves a vertex: their MeshChange lists the vertices whose mask changed, and
// MultiresMesh::setFreeze marks the BVH leaves owning them dirty, so the app patches
// the overlay as it patches a dab.

#include "core/undo/command.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cumadh {

class MultiresMesh;

class FreezeDelta final : public Command {
  public:
    // `vertices` ascending and unique; `before` and `after` one value per vertex.
    FreezeDelta(MultiresMesh& mesh, std::size_t level, std::vector<uint32_t> vertices,
                std::vector<float> before, std::vector<float> after, std::string label);

    std::size_t level() const { return m_level; }
    const MultiresMesh* mesh() const { return m_mesh; }
    std::span<const uint32_t> vertices() const { return m_vertices; }
    std::span<const float> before() const { return m_before; }
    std::span<const float> after() const { return m_after; }

    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;
    // Merges with a newer freeze change on the same mesh and level: the union of the
    // vertices, each with its oldest before-value and newest after-value.
    std::unique_ptr<Command> coalescedWith(const Command& newer) const override;

  private:
    void write(std::span<const float> values);

    MultiresMesh* m_mesh;
    std::size_t m_level;
    std::vector<uint32_t> m_vertices;
    std::vector<float> m_before;
    std::vector<float> m_after;
    std::string m_label;
};

// Records a Freeze brush stroke, as StrokeRecorder does a sculpt stroke: each vertex's
// mask value the first time the stroke reaches it, then the values after.
class FreezeRecorder {
  public:
    explicit FreezeRecorder(MultiresMesh& mesh) : m_mesh(mesh) {}

    // False if a stroke is being recorded or the level does not exist.
    bool beginStroke(std::size_t level);
    // Records the mask values of `vertices` not yet recorded in this stroke; call it
    // before writing them. Out-of-range ids are skipped.
    void recordBefore(std::span<const uint32_t> vertices);
    // Ends the stroke: null if no vertex was recorded or none changed, else the stroke's
    // delta (already applied) for UndoStack::push.
    std::unique_ptr<FreezeDelta> endStroke(std::string label);

    bool recording() const { return m_recording; }

  private:
    MultiresMesh& m_mesh;
    std::size_t m_level = 0;
    bool m_recording = false;
    std::vector<uint64_t> m_seen;    // one bit per vertex of the level; all clear between strokes
    std::vector<uint32_t> m_touched; // first-seen order
    std::vector<float> m_before;     // parallel to m_touched
};

// The whole-level operations (core/mesh/freeze_mask.h).
enum class FreezeOperation : uint8_t { Invert, Clear, Curvature, Border };

class FreezeLevelCommand final : public Command {
  public:
    // `threshold` is the relative curvature for FreezeOperation::Curvature.
    FreezeLevelCommand(MultiresMesh& mesh, std::size_t level, FreezeOperation operation,
                       float threshold = 0.0f);
    ~FreezeLevelCommand() override;

    FreezeOperation operation() const { return m_operation; }
    // After the first redo(): the vertices whose value changed.
    std::size_t changedCount() const;

    const std::string& label() const override { return m_label; }
    // The first call computes the new mask and writes it; false (nothing changed) if no
    // value would change or the level does not exist.
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;

  private:
    MultiresMesh* m_mesh;
    std::size_t m_level;
    FreezeOperation m_operation;
    float m_threshold;
    std::string m_label;
    std::unique_ptr<FreezeDelta> m_delta; // after the first redo()
};

} // namespace cumadh
