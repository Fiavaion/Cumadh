#pragma once

// The paint layer commands (MUDBOX_PARITY §7 "Paint layers: same panel, per channel";
// §9 "Layer stack per channel"; PRD M4 "paint layers with blend modes and opacity";
// ARCHITECTURE §2.5; ADR-019 as amended by the M4 paint slice): new, delete, duplicate,
// merge down, move up or down, and the properties (name, opacity, visibility, lock, blend
// mode), each a Command on ADR-010's undo stack.
//
// redo() applies the change (and is how the app runs it the first time, on the level
// worker under the mesh lock, as the sculpt layer commands run); undo() restores the
// stack exactly: the same layer ids in the same order, the same texels bit for bit, the
// same properties (tested). Each marks the composite tiles it can change dirty, and the
// app's paint flush recomposites them and uploads their regions. redo() is false, with
// nothing changed, when the command no longer applies (its layer is gone, or a merge has
// no layer below).
//
// Merge Down puts the layer over the one below it with the layer's own blend mode and
// opacity (blend_mode.h compositeLayer, the expression the composite uses), keeps the
// lower layer's name and properties and removes the merged one. The result equals the
// composite where the lower layer is Normal at full opacity, as Photoshop's merge does.
//
// Like every command they point into what they change: the stack must outlive them (the
// app clears the history with the scene).

#include "core/undo/command.h"
#include "paint/channel_stack.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cumadh::paint {

// Adds an empty layer on top of `stack`.
class AddPaintLayer final : public Command {
  public:
    AddPaintLayer(ChannelStack& stack, std::string name);
    // The new layer's id (after the first redo).
    uint32_t layer() const { return m_id; }
    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override { return sizeof(*this) + m_name.capacity(); }
    void collectChanges(std::vector<MeshChange>& /*out*/) const override {}

  private:
    ChannelStack* m_stack;
    std::string m_name;
    uint32_t m_id = 0;
    std::string m_label = "Add paint layer";
};

// Removes a layer, keeping it (texels and all) for undo.
class DeletePaintLayer final : public Command {
  public:
    DeletePaintLayer(ChannelStack& stack, uint32_t layer);
    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& /*out*/) const override {}

  private:
    ChannelStack* m_stack;
    uint32_t m_id;
    std::size_t m_index = 0;
    std::unique_ptr<PaintLayer> m_removed;
    std::string m_label = "Delete paint layer";
};

// Copies a layer (texels and properties) into a new layer just above it, named
// "<name> copy".
class DuplicatePaintLayer final : public Command {
  public:
    DuplicatePaintLayer(ChannelStack& stack, uint32_t layer);
    uint32_t layer() const { return m_copyId; } // the copy's id, after the first redo
    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& /*out*/) const override {}

  private:
    ChannelStack* m_stack;
    uint32_t m_sourceId;
    uint32_t m_copyId = 0;
    std::unique_ptr<PaintLayer> m_undone; // the copy while it is undone
    std::string m_label = "Duplicate paint layer";
};

// Merges a layer into the one below it (see above).
class MergePaintLayerDown final : public Command {
  public:
    MergePaintLayerDown(ChannelStack& stack, uint32_t layer);
    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& /*out*/) const override {}

  private:
    struct LowerTile {
        TileKey key;
        std::unique_ptr<Tile> before; // null: unallocated before the merge
    };
    ChannelStack* m_stack;
    uint32_t m_id;
    uint32_t m_lowerId = 0;
    std::size_t m_index = 0;
    std::unique_ptr<PaintLayer> m_removed;
    std::vector<LowerTile> m_lowerBefore;
    std::string m_label = "Merge paint layer down";
};

// Moves a layer one place up or down.
class MovePaintLayer final : public Command {
  public:
    MovePaintLayer(ChannelStack& stack, uint32_t layer, bool up);
    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override { return sizeof(*this); }
    void collectChanges(std::vector<MeshChange>& /*out*/) const override {}

  private:
    ChannelStack* m_stack;
    uint32_t m_id;
    bool m_up;
    std::size_t m_from = 0;
    std::string m_label;
};

// What the properties command sets.
struct PaintLayerProperties {
    std::string name;
    float opacity = 1.0f;
    bool visible = true;
    bool locked = false;
    BlendMode blend = BlendMode::Normal;

    friend bool operator==(const PaintLayerProperties&, const PaintLayerProperties&) = default;
};
PaintLayerProperties propertiesOf(const PaintLayer& layer);

// Sets a layer's properties; `label` names the change ("Paint layer opacity", ...).
class SetPaintLayerProperties final : public Command {
  public:
    SetPaintLayerProperties(ChannelStack& stack, uint32_t layer, PaintLayerProperties after,
                            std::string label);
    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override { return sizeof(*this) + m_label.capacity(); }
    void collectChanges(std::vector<MeshChange>& /*out*/) const override {}

  private:
    bool apply(const PaintLayerProperties& properties);

    ChannelStack* m_stack;
    uint32_t m_id;
    PaintLayerProperties m_before;
    PaintLayerProperties m_after;
    std::string m_label;
};

} // namespace cumadh::paint
