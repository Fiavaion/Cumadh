#include "paint/paint_layer_commands.h"

#include <optional>
#include <utility>

namespace cumadh::paint {
namespace {

// A layer's own copy of `source` (texels copied tile by tile), with id `id`.
PaintLayer copyOf(const PaintLayer& source, uint32_t id, std::string name) {
    PaintLayer copy{id,
                    std::move(name),
                    source.opacity,
                    source.visible,
                    source.locked,
                    source.blend,
                    TiledTexture(source.texels.format(), source.texels.side())};
    for (const TileKey& key : source.texels.keys()) {
        copy.texels.put(key, source.texels.find(key));
    }
    return copy;
}

std::size_t bytesOf(const std::unique_ptr<PaintLayer>& layer) {
    return layer ? sizeof(PaintLayer) + layer->name.capacity() + layer->texels.byteSize() : 0;
}

} // namespace

// ---- AddPaintLayer ---------------------------------------------------------------------

AddPaintLayer::AddPaintLayer(ChannelStack& stack, std::string name)
    : m_stack(&stack), m_name(std::move(name)) {}

bool AddPaintLayer::redo() {
    if (m_id == 0) {
        m_id = m_stack->addLayer(m_name);
        return true;
    }
    return m_stack->insertLayer(PaintLayer{m_id, m_name, 1.0f, true, false, BlendMode::Normal,
                                           TiledTexture(m_stack->format(), m_stack->side())},
                                m_stack->layers().size());
}

void AddPaintLayer::undo() { m_stack->removeLayer(m_id); }

// ---- DeletePaintLayer ------------------------------------------------------------------

DeletePaintLayer::DeletePaintLayer(ChannelStack& stack, uint32_t layer) : m_stack(&stack), m_id(layer) {}

bool DeletePaintLayer::redo() {
    const std::optional<std::size_t> index = m_stack->indexOf(m_id);
    if (!index) {
        return false;
    }
    m_index = *index;
    m_removed = std::make_unique<PaintLayer>(std::move(*m_stack->takeLayer(m_id)));
    return true;
}

void DeletePaintLayer::undo() {
    if (m_removed && m_stack->insertLayer(std::move(*m_removed), m_index)) {
        m_removed.reset();
    }
}

std::size_t DeletePaintLayer::byteSize() const { return sizeof(*this) + bytesOf(m_removed); }

// ---- DuplicatePaintLayer ---------------------------------------------------------------

DuplicatePaintLayer::DuplicatePaintLayer(ChannelStack& stack, uint32_t layer)
    : m_stack(&stack), m_sourceId(layer) {}

bool DuplicatePaintLayer::redo() {
    const std::optional<std::size_t> index = m_stack->indexOf(m_sourceId);
    if (!index) {
        return false;
    }
    if (m_undone) { // redo after undo: the same copy, the same id
        const bool inserted = m_stack->insertLayer(std::move(*m_undone), *index + 1);
        m_undone.reset();
        return inserted;
    }
    const PaintLayer& source = m_stack->layers()[*index];
    m_copyId = m_stack->nextLayerId();
    return m_stack->insertLayer(copyOf(source, m_copyId, source.name + " copy"), *index + 1);
}

void DuplicatePaintLayer::undo() {
    if (std::optional<PaintLayer> copy = m_stack->takeLayer(m_copyId)) {
        m_undone = std::make_unique<PaintLayer>(std::move(*copy));
    }
}

std::size_t DuplicatePaintLayer::byteSize() const {
    // While applied the copy's texels belong to the stack; the record holds them only
    // while it is undone. Counted either way, so the cap is not exceeded on undo.
    const PaintLayer* copy = m_stack->layer(m_copyId);
    return sizeof(*this) + (m_undone ? bytesOf(m_undone) : copy != nullptr ? copy->texels.byteSize() : 0);
}

// ---- MergePaintLayerDown ---------------------------------------------------------------

MergePaintLayerDown::MergePaintLayerDown(ChannelStack& stack, uint32_t layer)
    : m_stack(&stack), m_id(layer) {}

bool MergePaintLayerDown::redo() {
    const std::optional<std::size_t> index = m_stack->indexOf(m_id);
    if (!index || *index == 0) {
        return false; // gone, or nothing below
    }
    m_index = *index;
    const PaintLayer& upper = m_stack->layers()[m_index];
    m_lowerId = m_stack->layers()[m_index - 1].id;
    PaintLayer& lower = *m_stack->layer(m_lowerId);
    m_lowerBefore.clear();
    for (const TileKey& key : upper.texels.keys()) {
        const Tile* before = lower.texels.find(key);
        m_lowerBefore.push_back({key, before != nullptr ? std::make_unique<Tile>(*before) : nullptr});
        Tile& target = lower.texels.obtain(key);
        const Tile& source = *upper.texels.find(key);
        for (int texel = 0; texel < kTileTexels; ++texel) {
            target.store(texel,
                         compositeLayer(upper.blend, target.load(texel), source.load(texel), upper.opacity));
        }
        m_stack->markDirty(key);
    }
    m_removed = std::make_unique<PaintLayer>(std::move(*m_stack->takeLayer(m_id)));
    return true;
}

void MergePaintLayerDown::undo() {
    PaintLayer* lower = m_stack->layer(m_lowerId);
    if (!m_removed || lower == nullptr) {
        return;
    }
    for (const LowerTile& tile : m_lowerBefore) {
        lower->texels.put(tile.key, tile.before.get());
        m_stack->markDirty(tile.key);
    }
    if (m_stack->insertLayer(std::move(*m_removed), m_index)) {
        m_removed.reset();
    }
}

std::size_t MergePaintLayerDown::byteSize() const {
    std::size_t bytes = sizeof(*this) + bytesOf(m_removed) + m_lowerBefore.capacity() * sizeof(LowerTile);
    for (const LowerTile& tile : m_lowerBefore) {
        bytes += tile.before ? tile.before->byteSize() : 0;
    }
    return bytes;
}

// ---- MovePaintLayer --------------------------------------------------------------------

MovePaintLayer::MovePaintLayer(ChannelStack& stack, uint32_t layer, bool up)
    : m_stack(&stack), m_id(layer), m_up(up), m_label(up ? "Move paint layer up" : "Move paint layer down") {}

bool MovePaintLayer::redo() {
    const std::optional<std::size_t> index = m_stack->indexOf(m_id);
    if (!index || (m_up && *index + 1 >= m_stack->layers().size()) || (!m_up && *index == 0)) {
        return false;
    }
    m_from = *index;
    return m_stack->moveLayer(m_id, m_up ? m_from + 1 : m_from - 1);
}

void MovePaintLayer::undo() { m_stack->moveLayer(m_id, m_from); }

// ---- SetPaintLayerProperties -----------------------------------------------------------

PaintLayerProperties propertiesOf(const PaintLayer& layer) {
    return {layer.name, layer.opacity, layer.visible, layer.locked, layer.blend};
}

SetPaintLayerProperties::SetPaintLayerProperties(ChannelStack& stack, uint32_t layer,
                                                 PaintLayerProperties after, std::string label)
    : m_stack(&stack), m_id(layer), m_after(std::move(after)), m_label(std::move(label)) {}

bool SetPaintLayerProperties::redo() {
    const PaintLayer* layer = m_stack->layer(m_id);
    if (layer == nullptr) {
        return false;
    }
    m_before = propertiesOf(*layer);
    return apply(m_after);
}

void SetPaintLayerProperties::undo() { apply(m_before); }

bool SetPaintLayerProperties::apply(const PaintLayerProperties& p) {
    // Each setter marks what it changes (opacity, visibility and blend mark the layer's
    // tiles; the name and the lock change no texel).
    return m_stack->rename(m_id, p.name) && m_stack->setOpacity(m_id, p.opacity) &&
           m_stack->setVisible(m_id, p.visible) && m_stack->setLocked(m_id, p.locked) &&
           m_stack->setBlendMode(m_id, p.blend);
}

} // namespace cumadh::paint
