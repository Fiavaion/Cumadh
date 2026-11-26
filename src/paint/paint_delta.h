#pragma once

// The undo record of a paint stroke (ARCHITECTURE §2.5 "delta records", ADR-010's stack,
// ADR-019): for every 64 x 64 tile of the layer the stroke changed, the tile before and
// after it, whole (a missing tile meaning unallocated). Undo puts the befores back,
// redo the afters, and both mark the tiles dirty in the stack's composite. Tiles are
// copied bit for bit, so undo and redo are bit-exact by construction; tiles whose after
// equals their before are left out.
//
// Memory: a tile of 8-bit RGBA is 16 KB, so a stroke that touched 200 tiles holds
// about 6.4 MB (twice 3.2). byteSize() counts it all, and the UndoStack's memory cap
// (ADR-010) merges or drops the oldest entries: two paint strokes on the same layer
// merge into one record holding the older's befores and the newer's afters.
//
// Like every command it keeps a pointer to what it changes: the owner of the stack
// clears the history before destroying it (command.h). A layer that is gone (deleted by
// a later command that was itself undone, or never restored) makes undo and redo do
// nothing; layer commands that keep removed layers come with the Layers panel slice.

#include "core/undo/command.h"
#include "paint/tiled_texture.h"

#include <memory>
#include <string>
#include <vector>

namespace cumadh::paint {

class ChannelStack;

struct TileChange {
    TileKey key;
    std::unique_ptr<Tile> before; // null: the tile was unallocated
    std::unique_ptr<Tile> after;  // null: the tile is unallocated after
};

class PaintStrokeDelta final : public Command {
  public:
    // `changes` ascending by key, unique.
    PaintStrokeDelta(ChannelStack& stack, uint32_t layer, std::vector<TileChange> changes, std::string label);

    const ChannelStack* stack() const { return m_stack; }
    uint32_t layer() const { return m_layer; }
    const std::vector<TileChange>& changes() const { return m_changes; }

    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    // Paint changes no mesh: nothing to add (the stack's dirty tiles say what changed).
    void collectChanges(std::vector<MeshChange>& /*out*/) const override {}
    // Another PaintStrokeDelta on the same stack and layer: one record of both strokes.
    std::unique_ptr<Command> coalescedWith(const Command& newer) const override;

  private:
    void write(bool after);

    ChannelStack* m_stack;
    uint32_t m_layer;
    std::vector<TileChange> m_changes;
    std::string m_label;
};

} // namespace cumadh::paint
