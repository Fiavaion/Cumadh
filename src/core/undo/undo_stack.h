#pragma once

// The undo history (ARCHITECTURE §2.5, ADR-009; PRD M2 "Undo/redo with level-aware
// history; memory-capped"; MUDBOX_PARITY §8 Ctrl+Z / Ctrl+Y).
//
// A list of commands and an index: commands before the index are applied (undo goes
// back through them), commands from it on were undone (redo goes forward). Recording a
// command discards the redo branch. States are numbered by the index: state i is the
// mesh after the first i commands; the clean marker names one of them (the saved file).
//
// Grouping: commands recorded between beginGroup() and the matching endGroup() become
// one entry, undone and redone together (one stroke with its symmetric copies, say).
//
// Memory cap. totalBytes() is the sum of every recorded command's byteSize(), undone
// ones included. After a command is recorded, and when the budget is lowered, the
// oldest history shrinks until the total fits or one entry is left (the newest command
// is always kept, however large):
//   - if the two oldest entries merge into one (Command::coalescedWith: strokes on the
//     same mesh and level) no larger than the newer of them, they are merged. That frees
//     at least what dropping the oldest would, and keeps the oldest state reachable in
//     one step instead of two;
//   - otherwise the oldest entry is dropped, with the state before it.
// Only applied entries are trimmed; a redo branch is never cut into. States trimmed away
// cannot be returned to: if the clean state was one of them, no state is clean again
// until setClean() is called.
//
// Notifications go to one plain callback (no Qt), after every change of the history.
//
// Threads: not thread-safe. The UI thread dispatches undo and redo (ARCHITECTURE §7),
// and must not while a stroke worker owns the mesh.

#include "core/undo/command.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cre {

// Several commands as one entry: redone in order, undone in reverse.
class CommandGroup final : public Command {
  public:
    explicit CommandGroup(std::string label) : m_label(std::move(label)) {}

    void add(std::unique_ptr<Command> command) { m_commands.push_back(std::move(command)); }
    bool empty() const { return m_commands.empty(); }
    std::size_t size() const { return m_commands.size(); }

    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;

  private:
    std::string m_label;
    std::vector<std::unique_ptr<Command>> m_commands;
};

enum class UndoEvent {
    Recorded, // a command (or a closed group) was added; `command` is it
    Undone,   // `command` was undone
    Redone,   // `command` was redone
    Trimmed,  // the memory cap merged or dropped the oldest history
    Cleared,  // clear()
    Marked,   // setClean()
};

using UndoListener = std::function<void(UndoEvent event, const Command* command)>;

class UndoStack {
  public:
    static constexpr std::size_t kDefaultByteBudget = std::size_t{1} << 30; // 1 GiB

    explicit UndoStack(std::size_t byteBudget = kDefaultByteBudget) : m_budget(byteBudget) {}

    // Applies `command` (redo()) and records it. False, with the command dropped and
    // the history unchanged, if it could not apply.
    bool execute(std::unique_ptr<Command> command);
    // Records a command the caller has already applied (a stroke's delta).
    void push(std::unique_ptr<Command> command);

    bool canUndo() const { return m_index > 0 && !inGroup(); }
    bool canRedo() const { return m_index < m_entries.size() && !inGroup(); }
    // False (nothing done) if there is nothing to undo or redo, or a group is open.
    bool undo();
    bool redo();

    // Opens a group; nested begin/end pairs join the outermost group.
    void beginGroup(std::string label);
    // Closes the innermost group; the outermost one's commands become one entry (none
    // if it is empty). False if no group is open.
    bool endGroup();
    bool inGroup() const { return m_groupDepth > 0; }

    // Marks the current state as clean (saved); isClean() is true until it changes.
    void setClean();
    bool isClean() const { return m_clean == m_index; }

    // Forgets every command (the mesh keeps its state) and ends any open group. Call it
    // before destroying a mesh the commands point to.
    void clear();

    std::size_t count() const { return m_entries.size(); }
    std::size_t index() const { return m_index; }
    const Command& command(std::size_t i) const { return *m_entries[i].command; }

    std::size_t byteBudget() const { return m_budget; }
    // Changes the budget and trims to it at once.
    void setByteBudget(std::size_t bytes);
    std::size_t totalBytes() const { return m_totalBytes; }

    void setListener(UndoListener listener) { m_listener = std::move(listener); }

  private:
    struct Entry {
        std::unique_ptr<Command> command;
        std::size_t bytes = 0; // command->byteSize() after its last undo or redo
    };

    void record(std::unique_ptr<Command> command);
    void discardRedoBranch();
    void remeasure(std::size_t i);
    void trimToBudget();
    // Removes state `state` (1 <= state for a merge, 0 for a drop) from the numbering.
    void forgetState(std::size_t state);
    void notify(UndoEvent event, const Command* command) const;

    std::vector<Entry> m_entries;
    std::size_t m_index = 0;
    std::optional<std::size_t> m_clean = 0; // the empty history starts clean
    std::size_t m_budget;
    std::size_t m_totalBytes = 0;
    std::unique_ptr<CommandGroup> m_group; // the open outermost group
    int m_groupDepth = 0;
    UndoListener m_listener;
};

// A budget of `fraction` of `ramBytes` (the platform layer reports the machine's RAM;
// core makes no OS calls), for UndoStack::setByteBudget.
std::size_t undoBudgetForRam(uint64_t ramBytes, double fraction);

} // namespace cre
