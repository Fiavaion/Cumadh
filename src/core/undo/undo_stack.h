#pragma once

// The undo history (ARCHITECTURE §2.5, ADR-010; PRD M2 "Undo/redo with level-aware
// history; memory-capped"; MUDBOX_PARITY §8 Ctrl+Z / Ctrl+Y).
//
// A list of commands and an index: commands before the index are applied (undo goes
// back through them), commands from it on were undone (redo goes forward). Recording a
// command discards the redo branch. States are numbered by the index: state i is the
// mesh after the first i commands; the clean marker names one of them (the saved file).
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
// Threads (ARCHITECTURE §7, ADR-010, ADR-011): not thread-safe; one thread (the UI
// thread) owns the stack and is the only one to call it. An undo or redo that must run
// on a worker (it may re-smooth levels for seconds) is split in three:
//   1. the owner lends the command: beginUndo() / beginRedo() return it and the stack
//      is then *lent*;
//   2. the worker runs Command::undo() or redo() on that command, and collectChanges(),
//      and touches nothing else of the stack;
//   3. the owner settles it with finishStep(), which moves the index and remeasures.
// While the stack is lent it refuses every change (push, execute, undo, redo, a second
// begin, clear, setByteBudget return false and change nothing), so no call on the
// owner's thread can destroy or replace the command the worker is running. The owner
// must not let the stack be destroyed while it is lent (join the worker first). A
// stroke worker never touches the stack: its record is pushed by the owner afterwards.

#include "core/undo/command.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace cumadh {

enum class UndoEvent {
    Recorded, // a command was added; `command` is it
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
    // the history unchanged, if it could not apply or the stack is lent.
    bool execute(std::unique_ptr<Command> command);
    // Records a command the caller has already applied (a stroke's delta). False, with
    // the command dropped, if it is null or the stack is lent.
    bool push(std::unique_ptr<Command> command);

    bool canUndo() const { return m_index > 0 && !lent(); }
    bool canRedo() const { return m_index < m_entries.size() && !lent(); }
    // Undo or redo here and now. False (nothing done) if there is nothing to undo or
    // redo, or the stack is lent.
    bool undo();
    bool redo();

    // ---- An undo or redo run on another thread (see above) ----
    // Lends the command undo() / redo() would run, or returns null (nothing lent) if
    // there is none or the stack is already lent.
    Command* beginUndo();
    Command* beginRedo();
    // Settles the lent command: `applied` says whether its undo() or redo() ran (false
    // after a failure or an exception: the index stays). No-op if nothing is lent.
    void finishStep(bool applied);
    bool lent() const { return m_lent.has_value(); }

    // Marks the current state as clean (saved); isClean() is true until it changes.
    void setClean();
    bool isClean() const { return m_clean == m_index; }

    // Forgets every command (the mesh keeps its state). Call it before destroying a
    // mesh the commands point to. False, with nothing forgotten, while the stack is lent.
    bool clear();

    std::size_t count() const { return m_entries.size(); }
    std::size_t index() const { return m_index; }
    const Command& command(std::size_t i) const { return *m_entries[i].command; }

    std::size_t byteBudget() const { return m_budget; }
    // Changes the budget and trims to it at once. False, with nothing changed, while
    // the stack is lent.
    bool setByteBudget(std::size_t bytes);
    std::size_t totalBytes() const { return m_totalBytes; }

    void setListener(UndoListener listener) { m_listener = std::move(listener); }

  private:
    struct Entry {
        std::unique_ptr<Command> command;
        std::size_t bytes = 0; // command->byteSize() after its last undo or redo
    };

    struct Lent {
        std::size_t entry = 0; // the lent command's index in m_entries
        bool undo = true;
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
    std::optional<Lent> m_lent; // a command running on another thread
    UndoListener m_listener;
};

// A budget of `fraction` of `ramBytes` (the platform layer reports the machine's RAM;
// core makes no OS calls), for UndoStack::setByteBudget.
std::size_t undoBudgetForRam(uint64_t ramBytes, double fraction);

} // namespace cumadh
