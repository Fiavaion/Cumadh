#include "core/undo/undo_stack.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cumadh {

// ---- UndoStack -----------------------------------------------------------------

bool UndoStack::execute(std::unique_ptr<Command> command) {
    if (!command || lent() || !command->redo()) {
        return false;
    }
    return push(std::move(command));
}

bool UndoStack::push(std::unique_ptr<Command> command) {
    if (!command || lent()) {
        return false;
    }
    discardRedoBranch();
    record(std::move(command));
    return true;
}

void UndoStack::record(std::unique_ptr<Command> command) {
    const std::size_t bytes = command->byteSize();
    m_entries.push_back(Entry{std::move(command), bytes});
    m_totalBytes += bytes;
    m_index = m_entries.size();
    notify(UndoEvent::Recorded, m_entries.back().command.get());
    trimToBudget();
}

void UndoStack::discardRedoBranch() {
    for (std::size_t i = m_index; i < m_entries.size(); ++i) {
        m_totalBytes -= m_entries[i].bytes;
    }
    m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(m_index), m_entries.end());
    if (m_clean && *m_clean > m_index) {
        m_clean.reset(); // the saved state was on the discarded branch
    }
}

bool UndoStack::undo() {
    Command* command = beginUndo();
    if (command == nullptr) {
        return false;
    }
    command->undo();
    finishStep(true);
    return true;
}

bool UndoStack::redo() {
    Command* command = beginRedo();
    if (command == nullptr) {
        return false;
    }
    const bool applied = command->redo(); // "after a successful first call it must succeed"
    finishStep(applied);
    return applied;
}

Command* UndoStack::beginUndo() {
    if (!canUndo()) {
        return nullptr;
    }
    m_lent = Lent{m_index - 1, true};
    return m_entries[m_index - 1].command.get();
}

Command* UndoStack::beginRedo() {
    if (!canRedo()) {
        return nullptr;
    }
    m_lent = Lent{m_index, false};
    return m_entries[m_index].command.get();
}

void UndoStack::finishStep(bool applied) {
    if (!m_lent) {
        return;
    }
    const Lent step = *m_lent;
    m_lent.reset();
    remeasure(step.entry); // an undone level command holds its level, whatever happened
    if (!applied) {
        return;
    }
    m_index = step.undo ? step.entry : step.entry + 1;
    notify(step.undo ? UndoEvent::Undone : UndoEvent::Redone, m_entries[step.entry].command.get());
}

void UndoStack::remeasure(std::size_t i) {
    Entry& entry = m_entries[i];
    m_totalBytes -= entry.bytes;
    entry.bytes = entry.command->byteSize();
    m_totalBytes += entry.bytes;
}

void UndoStack::setClean() {
    m_clean = m_index;
    notify(UndoEvent::Marked, nullptr);
}

bool UndoStack::clear() {
    if (lent()) {
        return false; // a worker is running one of the commands
    }
    m_entries.clear();
    m_index = 0;
    m_totalBytes = 0;
    m_clean.reset(); // the mesh's state no longer matches any recorded state
    notify(UndoEvent::Cleared, nullptr);
    return true;
}

bool UndoStack::setByteBudget(std::size_t bytes) {
    if (lent()) {
        return false;
    }
    m_budget = bytes;
    trimToBudget();
    return true;
}

void UndoStack::trimToBudget() {
    bool trimmed = false;
    // Only applied entries (before m_index) are trimmed, and one entry always stays.
    while (m_totalBytes > m_budget && m_index > 0 && m_entries.size() > 1) {
        Entry& oldest = m_entries[0];
        if (m_index >= 2) {
            Entry& next = m_entries[1];
            std::unique_ptr<Command> merged = oldest.command->coalescedWith(*next.command);
            if (merged && merged->byteSize() <= next.bytes) {
                const std::size_t bytes = merged->byteSize();
                m_totalBytes = m_totalBytes - oldest.bytes - next.bytes + bytes;
                next = Entry{std::move(merged), bytes};
                m_entries.erase(m_entries.begin());
                forgetState(1); // the state between the two is gone
                trimmed = true;
                continue;
            }
        }
        m_totalBytes -= oldest.bytes;
        m_entries.erase(m_entries.begin());
        forgetState(0);
        trimmed = true;
    }
    if (trimmed) {
        notify(UndoEvent::Trimmed, nullptr);
    }
}

void UndoStack::forgetState(std::size_t state) {
    if (m_clean) {
        if (*m_clean == state) {
            m_clean.reset();
        } else if (*m_clean > state) {
            --*m_clean;
        }
    }
    --m_index;
}

void UndoStack::notify(UndoEvent event, const Command* command) const {
    if (m_listener) {
        m_listener(event, command);
    }
}

std::size_t undoBudgetForRam(uint64_t ramBytes, double fraction) {
    const double bytes = std::floor(static_cast<double>(ramBytes) * std::clamp(fraction, 0.0, 1.0));
    return static_cast<std::size_t>(bytes);
}

} // namespace cumadh
