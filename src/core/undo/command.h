#pragma once

// One undoable change (ARCHITECTURE §2.5: command pattern with delta records).
//
// A command is recorded *after* it has been applied: UndoStack::execute applies it by
// calling redo(), UndoStack::push records one the caller already applied (a stroke,
// whose dabs wrote the mesh while the recorder watched). From then on the stack calls
// undo() and redo() alternately, never twice in a row.
//
// Commands hold a pointer to what they change (like QUndoCommand); whoever owns that
// object must clear the stack before destroying it.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cumadh {

class MultiresMesh;

// What an undo or redo changed, for the caller to mark BVH nodes dirty and re-upload
// (the undo module does not know the BVH). If the mesh's active level differs from
// before the call, the whole shown level must be re-uploaded whatever this says.
struct MeshChange {
    const MultiresMesh* mesh = nullptr;
    std::size_t level = 0;                // the level whose vertices moved
    std::span<const uint32_t> vertices{}; // the vertices that moved, ascending
    bool topology = false;                // levels were added or removed: rebuild everything
};

class Command {
  public:
    virtual ~Command() = default;

    // Short user-visible name ("Sculpt stroke", "Add level"), for the Edit menu.
    virtual const std::string& label() const = 0;

    // Applies the command (again). False, with nothing changed, if it cannot apply;
    // UndoStack::execute then drops it. After a successful first call it must succeed.
    virtual bool redo() = 0;
    virtual void undo() = 0;

    // Bytes this command holds now: the object itself plus every heap allocation it
    // owns (vector capacities). It may differ between the undone and the done state
    // (a deleted level is held only while it is deleted).
    virtual std::size_t byteSize() const = 0;

    // Appends what the last undo() or redo() changed.
    virtual void collectChanges(std::vector<MeshChange>& out) const = 0;

    // One command equivalent to this one followed by `newer`, or null if they cannot be
    // merged. Used to shrink the oldest history under the memory cap (UndoStack).
    virtual std::unique_ptr<Command> coalescedWith(const Command& /*newer*/) const { return nullptr; }
};

} // namespace cumadh
