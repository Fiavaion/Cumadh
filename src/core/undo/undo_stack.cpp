#include "core/undo/undo_stack.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cre {

// ---- CommandGroup --------------------------------------------------------------

bool CommandGroup::redo() {
    for (const std::unique_ptr<Command>& command : m_commands) {
        command->redo();
    }
    return true;
}

void CommandGroup::undo() {
    for (auto it = m_commands.rbegin(); it != m_commands.rend(); ++it) {
        (*it)->undo();
    }
}

std::size_t CommandGroup::byteSize() const {
    std::size_t bytes = sizeof(CommandGroup) + m_commands.capacity() * sizeof(std::unique_ptr<Command>);
    for (const std::unique_ptr<Command>& command : m_commands) {
        bytes += command->byteSize();
    }
    return bytes;
}

void CommandGroup::collectChanges(std::vector<MeshChange>& out) const {
    for (const std::unique_ptr<Command>& command : m_commands) {
        command->collectChanges(out);
    }
}

// ---- UndoStack -----------------------------------------------------------------

bool UndoStack::execute(std::unique_ptr<Command> command) {
    if (!command || !command->redo()) {
        return false;
    }
    push(std::move(command));
    return true;
}

void UndoStack::push(std::unique_ptr<Command> command) {
    if (!command) {
        return;
    }
    if (inGroup()) {
        if (m_group->empty()) {
            discardRedoBranch(); // the group's first command already changed the mesh
        }
        m_group->add(std::move(command));
        return;
    }
    discardRedoBranch();
    record(std::move(command));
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
    if (!canUndo()) {
        return false;
    }
    --m_index;
    m_entries[m_index].command->undo();
    remeasure(m_index);
    notify(UndoEvent::Undone, m_entries[m_index].command.get());
    return true;
}

bool UndoStack::redo() {
    if (!canRedo()) {
        return false;
    }
    m_entries[m_index].command->redo();
    remeasure(m_index);
    ++m_index;
    notify(UndoEvent::Redone, m_entries[m_index - 1].command.get());
    return true;
}

void UndoStack::remeasure(std::size_t i) {
    Entry& entry = m_entries[i];
    m_totalBytes -= entry.bytes;
    entry.bytes = entry.command->byteSize();
    m_totalBytes += entry.bytes;
}

void UndoStack::beginGroup(std::string label) {
    if (m_groupDepth++ == 0) {
        m_group = std::make_unique<CommandGroup>(std::move(label));
    }
}

bool UndoStack::endGroup() {
    if (m_groupDepth == 0) {
        return false;
    }
    if (--m_groupDepth == 0) {
        std::unique_ptr<CommandGroup> group = std::move(m_group);
        if (!group->empty()) {
            record(std::move(group)); // its first command already discarded the redo branch
        }
    }
    return true;
}

void UndoStack::setClean() {
    m_clean = m_index;
    notify(UndoEvent::Marked, nullptr);
}

void UndoStack::clear() {
    m_entries.clear();
    m_index = 0;
    m_totalBytes = 0;
    m_clean.reset(); // the mesh's state no longer matches any recorded state
    m_group.reset();
    m_groupDepth = 0;
    notify(UndoEvent::Cleared, nullptr);
}

void UndoStack::setByteBudget(std::size_t bytes) {
    m_budget = bytes;
    trimToBudget();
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

} // namespace cre
