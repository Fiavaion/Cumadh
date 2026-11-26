#include "paint/paint_delta.h"

#include "paint/channel_stack.h"

#include <utility>

namespace cumadh::paint {
namespace {

std::unique_ptr<Tile> copyOf(const std::unique_ptr<Tile>& tile) {
    return tile ? std::make_unique<Tile>(*tile) : nullptr;
}

} // namespace

PaintStrokeDelta::PaintStrokeDelta(ChannelStack& stack, uint32_t layer, std::vector<TileChange> changes,
                                   std::string label)
    : m_stack(&stack), m_layer(layer), m_changes(std::move(changes)), m_label(std::move(label)) {}

void PaintStrokeDelta::write(bool after) {
    PaintLayer* layer = m_stack->layer(m_layer);
    if (layer == nullptr) {
        return;
    }
    for (const TileChange& change : m_changes) {
        layer->texels.put(change.key, after ? change.after.get() : change.before.get());
        m_stack->markDirty(change.key);
    }
}

bool PaintStrokeDelta::redo() {
    write(true);
    return true;
}

void PaintStrokeDelta::undo() { write(false); }

std::size_t PaintStrokeDelta::byteSize() const {
    std::size_t bytes =
        sizeof(PaintStrokeDelta) + m_label.capacity() + m_changes.capacity() * sizeof(TileChange);
    for (const TileChange& change : m_changes) {
        bytes +=
            (change.before ? change.before->byteSize() : 0) + (change.after ? change.after->byteSize() : 0);
    }
    return bytes;
}

std::unique_ptr<Command> PaintStrokeDelta::coalescedWith(const Command& newer) const {
    const auto* next = dynamic_cast<const PaintStrokeDelta*>(&newer);
    if (next == nullptr || next->m_stack != m_stack || next->m_layer != m_layer) {
        return nullptr;
    }
    // Merge the two ascending lists: the older's before, the newer's after.
    std::vector<TileChange> merged;
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < m_changes.size() || j < next->m_changes.size()) {
        const bool takeOlder = j == next->m_changes.size() ||
                               (i < m_changes.size() && m_changes[i].key < next->m_changes[j].key);
        const bool takeNewer = i == m_changes.size() ||
                               (j < next->m_changes.size() && next->m_changes[j].key < m_changes[i].key);
        if (takeOlder) {
            merged.push_back({m_changes[i].key, copyOf(m_changes[i].before), copyOf(m_changes[i].after)});
            ++i;
        } else if (takeNewer) {
            merged.push_back({next->m_changes[j].key, copyOf(next->m_changes[j].before),
                              copyOf(next->m_changes[j].after)});
            ++j;
        } else { // the same tile in both
            if (!sameContent(m_changes[i].before.get(), next->m_changes[j].after.get())) {
                merged.push_back(
                    {m_changes[i].key, copyOf(m_changes[i].before), copyOf(next->m_changes[j].after)});
            }
            ++i;
            ++j;
        }
    }
    return std::make_unique<PaintStrokeDelta>(*m_stack, m_layer, std::move(merged), next->m_label);
}

} // namespace cumadh::paint
