#pragma once

// Undoable sculpt layer operations (MUDBOX_PARITY §7 "Sculpt layers": New, Duplicate,
// Delete, Merge Down, opacity, mute, lock, rename, reorder; PRD M3; ADR-013).
//
// A layer lives in one level's stack (sculpt_layers.h). Every operation here is a
// command, so it is undone and redone bit for bit like a stroke (ADR-010): each keeps
// what it removes or replaces (a deleted layer, a merged pair's lower layer, the base
// detail a merge overwrote) and recomputes, through MultiresUndoAccess::refreshFinals,
// the final positions of exactly the vertices whose total offset it may change: those
// where an affected layer has a non-zero offset. Those vertices are what collectChanges
// reports, so the app patches only their BVH leaves on the GPU (ADR-009).
//
// Like every command, each shows the level it concerns before it acts (ADR-010:
// level-aware history). Each is recorded after it was applied: the app runs redo() on
// its worker and pushes the command (LevelController::runLayerCommand); tests may use
// UndoStack::execute. redo() returns false, with nothing changed, if the operation does
// not apply (no such layer, the level is the base, a move past the end, a merge into a
// hidden or locked layer, a property already at the value).
//
// Merge Down (the layer into the one below it, or into the base detail when it is the
// bottom layer) keeps what is seen: the merged layer holds lower.opacity x lower +
// upper.opacity x upper at opacity 1 (both must be visible and unlocked). Merged into the
// base detail the finals do not change by a bit (the bottom layer is the first term of
// the sum); merged into a layer they may change in the last bit, as the sum is regrouped.

#include "core/multires/multires_mesh.h"
#include "core/multires/sculpt_layers.h"
#include "core/undo/command.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cumadh {

// Common part: the mesh, the level, the label, and the vertices the last undo or redo
// recomputed.
class LayerCommand : public Command {
  public:
    std::size_t level() const { return m_level; }
    const std::string& label() const override { return m_label; }
    void collectChanges(std::vector<MeshChange>& out) const override;

  protected:
    LayerCommand(MultiresMesh& mesh, std::size_t level, std::string label);
    // Shows the command's level and returns its stack; null (nothing changed) if the
    // level does not exist, is the base, or cannot be shown.
    LayerStack* begin();
    // Recomputes the finals of `vertices` (ascending, unique) and remembers them.
    void refresh(std::vector<uint32_t> vertices);
    std::size_t commonBytes() const;

    MultiresMesh* m_mesh;
    std::size_t m_level;
    std::string m_label;
    std::vector<uint32_t> m_changed;
};

// The vertices where `layer` adds to the total offset: its non-zero offsets if it is
// visible, none otherwise.
std::vector<uint32_t> layerInfluence(const SculptLayer& layer);

// MUDBOX_PARITY §7 "New": an empty layer on top of the level's stack, visible, opacity 1.
class AddLayerCommand final : public LayerCommand {
  public:
    AddLayerCommand(MultiresMesh& mesh, std::size_t level, std::string name);
    // The new layer's id (valid after the first redo).
    uint32_t id() const { return m_id; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;

  private:
    std::string m_name;
    uint32_t m_id = kBaseDetail;
    uint32_t m_nextIdBefore = 1;
    std::size_t m_index = 0;
};

// MUDBOX_PARITY §7 "Delete" (§8 Delete).
class DeleteLayerCommand final : public LayerCommand {
  public:
    DeleteLayerCommand(MultiresMesh& mesh, std::size_t level, uint32_t id);
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;

  private:
    uint32_t m_id;
    std::size_t m_index = 0;
    std::optional<SculptLayer> m_held; // while deleted
};

// MUDBOX_PARITY §7 "Duplicate": a copy right above the layer, named `name`.
class DuplicateLayerCommand final : public LayerCommand {
  public:
    DuplicateLayerCommand(MultiresMesh& mesh, std::size_t level, uint32_t source, std::string name);
    uint32_t id() const { return m_id; } // the copy's id (valid after the first redo)
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;

  private:
    uint32_t m_source;
    std::string m_name;
    uint32_t m_id = kBaseDetail;
    uint32_t m_nextIdBefore = 1;
    std::size_t m_index = 0;
    std::optional<SculptLayer> m_held; // the copy, while undone
};

// MUDBOX_PARITY §7 "reorder": one place up (towards the top, +1) or down (-1).
class MoveLayerCommand final : public LayerCommand {
  public:
    MoveLayerCommand(MultiresMesh& mesh, std::size_t level, uint32_t id, int step);
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override { return commonBytes(); }

  private:
    bool swapWithNeighbour(LayerStack& stack, int step);
    uint32_t m_id;
    int m_step;
};

// MUDBOX_PARITY §7 "Merge Down" (see above).
class MergeLayerDownCommand final : public LayerCommand {
  public:
    MergeLayerDownCommand(MultiresMesh& mesh, std::size_t level, uint32_t id);
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;

  private:
    uint32_t m_id;
    std::size_t m_index = 0;
    std::optional<SculptLayer> m_upper;       // the merged layer, while merged
    std::optional<SculptLayer> m_lowerBefore; // the layer below as it was, while merged
    std::vector<Vec3> m_detailBefore;         // into the base detail: its old values at m_changed
};

enum class LayerProperty { Opacity, Visible, Locked, Name };

// MUDBOX_PARITY §7 opacity (-100..100 %), mute, lock, rename.
class LayerPropertyCommand final : public LayerCommand {
  public:
    static std::unique_ptr<LayerPropertyCommand> opacity(MultiresMesh& mesh, std::size_t level, uint32_t id,
                                                         float value);
    static std::unique_ptr<LayerPropertyCommand> visible(MultiresMesh& mesh, std::size_t level, uint32_t id,
                                                         bool value);
    static std::unique_ptr<LayerPropertyCommand> locked(MultiresMesh& mesh, std::size_t level, uint32_t id,
                                                        bool value);
    static std::unique_ptr<LayerPropertyCommand> rename(MultiresMesh& mesh, std::size_t level, uint32_t id,
                                                        std::string name);

    LayerProperty property() const { return m_property; }
    uint32_t id() const { return m_id; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;

  private:
    struct Value {
        float opacity = 1.0f;
        bool flag = false;
        std::string name;
    };
    LayerPropertyCommand(MultiresMesh& mesh, std::size_t level, uint32_t id, LayerProperty property,
                         Value after, std::string label);
    // Writes `value` into the layer and refreshes what it changes.
    void apply(SculptLayer& layer, const Value& value);
    Value read(const SculptLayer& layer) const;
    bool same(const Value& a, const Value& b) const;

    uint32_t m_id;
    LayerProperty m_property;
    Value m_before;
    Value m_after;
    bool m_applied = false;
};

} // namespace cumadh
