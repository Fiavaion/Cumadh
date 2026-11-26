#include "core/undo/layer_commands.h"

#include "core/undo/multires_access.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace cumadh {
namespace {

std::vector<uint32_t> unite(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    std::vector<uint32_t> both;
    both.reserve(a.size() + b.size());
    std::set_union(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(both));
    return both;
}

std::size_t layerBytes(const std::optional<SculptLayer>& layer) {
    return layer ? layer->offsets.byteSize() + layer->name.capacity() : 0;
}

std::size_t vertexCount(const MultiresMesh& mesh, std::size_t level) {
    return mesh.level(level).positions.size();
}

} // namespace

std::vector<uint32_t> layerInfluence(const SculptLayer& layer) {
    return layer.visible ? layer.offsets.nonZeroVertices() : std::vector<uint32_t>{};
}

// ---- LayerCommand -----------------------------------------------------------------

LayerCommand::LayerCommand(MultiresMesh& mesh, std::size_t level, std::string label)
    : m_mesh(&mesh), m_level(level), m_label(std::move(label)) {}

void LayerCommand::collectChanges(std::vector<MeshChange>& out) const {
    out.push_back(MeshChange{m_mesh, m_level, m_changed, false});
}

LayerStack* LayerCommand::begin() {
    m_changed.clear();
    if (m_level == 0 || m_level >= m_mesh->levelCount()) {
        return nullptr;
    }
    // Undo and redo show the level they concern (ADR-010); the offsets mean nothing
    // unless the level is current.
    std::string error;
    if (!m_mesh->setActiveLevel(m_level, &error)) {
        spdlog::error("layers: cannot show level {}: {}", m_level, error);
        return nullptr;
    }
    return &MultiresUndoAccess::layers(*m_mesh, m_level);
}

void LayerCommand::refresh(std::vector<uint32_t> vertices) {
    m_changed = std::move(vertices);
    MultiresUndoAccess::refreshFinals(*m_mesh, m_level, m_changed);
}

std::size_t LayerCommand::commonBytes() const { return m_changed.capacity() * sizeof(uint32_t); }

// ---- Add ----------------------------------------------------------------------------

AddLayerCommand::AddLayerCommand(MultiresMesh& mesh, std::size_t level, std::string name)
    : LayerCommand(mesh, level, "Add layer"), m_name(std::move(name)) {}

bool AddLayerCommand::redo() {
    LayerStack* stack = begin();
    if (stack == nullptr) {
        return false;
    }
    if (m_id == kBaseDetail) { // the first time: take the stack's next id
        m_id = stack->nextId;
        m_nextIdBefore = stack->nextId;
    }
    SculptLayer layer;
    layer.id = m_id;
    layer.name = m_name;
    layer.offsets = SparseOffsets(vertexCount(*m_mesh, m_level));
    stack->layers.push_back(std::move(layer));
    stack->nextId = m_id + 1;
    m_index = stack->layers.size() - 1;
    return true; // an empty layer moves nothing
}

void AddLayerCommand::undo() {
    if (LayerStack* stack = begin()) {
        stack->layers.erase(stack->layers.begin() + static_cast<std::ptrdiff_t>(m_index));
        stack->nextId = m_nextIdBefore;
    }
}

std::size_t AddLayerCommand::byteSize() const { return sizeof(*this) + commonBytes() + m_name.capacity(); }

// ---- Delete -------------------------------------------------------------------------

DeleteLayerCommand::DeleteLayerCommand(MultiresMesh& mesh, std::size_t level, uint32_t id)
    : LayerCommand(mesh, level, "Delete layer"), m_id(id) {}

bool DeleteLayerCommand::redo() {
    LayerStack* stack = begin();
    const std::optional<std::size_t> index = stack != nullptr ? stack->indexOf(m_id) : std::nullopt;
    if (!index) {
        return false;
    }
    m_index = *index;
    m_held = std::move(stack->layers[m_index]);
    stack->layers.erase(stack->layers.begin() + static_cast<std::ptrdiff_t>(m_index));
    refresh(layerInfluence(*m_held));
    return true;
}

void DeleteLayerCommand::undo() {
    LayerStack* stack = begin();
    if (stack == nullptr || !m_held) {
        return;
    }
    stack->layers.insert(stack->layers.begin() + static_cast<std::ptrdiff_t>(m_index), std::move(*m_held));
    m_held.reset();
    refresh(layerInfluence(stack->layers[m_index]));
}

std::size_t DeleteLayerCommand::byteSize() const {
    return sizeof(*this) + commonBytes() + layerBytes(m_held);
}

// ---- Duplicate ----------------------------------------------------------------------

DuplicateLayerCommand::DuplicateLayerCommand(MultiresMesh& mesh, std::size_t level, uint32_t source,
                                             std::string name)
    : LayerCommand(mesh, level, "Duplicate layer"), m_source(source), m_name(std::move(name)) {}

bool DuplicateLayerCommand::redo() {
    LayerStack* stack = begin();
    const std::optional<std::size_t> source = stack != nullptr ? stack->indexOf(m_source) : std::nullopt;
    if (!source) {
        return false;
    }
    SculptLayer copy;
    if (m_held) {
        copy = std::move(*m_held); // redone: the same copy, the same id
        m_held.reset();
    } else {
        copy = stack->layers[*source];
        m_id = stack->nextId;
        m_nextIdBefore = stack->nextId;
        copy.id = m_id;
        copy.name = m_name;
    }
    m_index = *source + 1;
    stack->layers.insert(stack->layers.begin() + static_cast<std::ptrdiff_t>(m_index), std::move(copy));
    stack->nextId = m_id + 1;
    refresh(layerInfluence(stack->layers[m_index]));
    return true;
}

void DuplicateLayerCommand::undo() {
    LayerStack* stack = begin();
    if (stack == nullptr) {
        return;
    }
    m_held = std::move(stack->layers[m_index]);
    stack->layers.erase(stack->layers.begin() + static_cast<std::ptrdiff_t>(m_index));
    stack->nextId = m_nextIdBefore;
    refresh(layerInfluence(*m_held));
}

std::size_t DuplicateLayerCommand::byteSize() const {
    return sizeof(*this) + commonBytes() + m_name.capacity() + layerBytes(m_held);
}

// ---- Move ---------------------------------------------------------------------------

MoveLayerCommand::MoveLayerCommand(MultiresMesh& mesh, std::size_t level, uint32_t id, int step)
    : LayerCommand(mesh, level, step > 0 ? "Move layer up" : "Move layer down"), m_id(id), m_step(step) {}

bool MoveLayerCommand::swapWithNeighbour(LayerStack& stack, int step) {
    const std::optional<std::size_t> index = stack.indexOf(m_id);
    if (!index || (step < 0 && *index == 0) || (step > 0 && *index + 1 >= stack.layers.size()) || step == 0) {
        return false;
    }
    const std::size_t other = step > 0 ? *index + 1 : *index - 1;
    // The order of the sum changes only where both layers add something.
    std::vector<uint32_t> vertices =
        unite(layerInfluence(stack.layers[*index]), layerInfluence(stack.layers[other]));
    std::swap(stack.layers[*index], stack.layers[other]);
    refresh(std::move(vertices));
    return true;
}

bool MoveLayerCommand::redo() {
    LayerStack* stack = begin();
    return stack != nullptr && swapWithNeighbour(*stack, m_step);
}

void MoveLayerCommand::undo() {
    if (LayerStack* stack = begin()) {
        swapWithNeighbour(*stack, -m_step);
    }
}

// ---- Merge down ---------------------------------------------------------------------

MergeLayerDownCommand::MergeLayerDownCommand(MultiresMesh& mesh, std::size_t level, uint32_t id)
    : LayerCommand(mesh, level, "Merge layer down"), m_id(id) {}

bool MergeLayerDownCommand::redo() {
    LayerStack* stack = begin();
    const std::optional<std::size_t> index = stack != nullptr ? stack->indexOf(m_id) : std::nullopt;
    if (!index) {
        return false;
    }
    SculptLayer& upper = stack->layers[*index];
    if (!upper.visible || upper.locked) {
        return false;
    }
    m_index = *index;
    std::vector<uint32_t> vertices;
    if (m_index == 0) {
        // Into the base detail: detail + opacity * offset, the first term of the sum, so
        // the finals keep their bits.
        vertices = upper.offsets.nonZeroVertices();
        std::vector<Vec3>& detail = MultiresUndoAccess::detail(*m_mesh, m_level);
        m_detailBefore.resize(vertices.size());
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            const uint32_t v = vertices[i];
            m_detailBefore[i] = detail[v];
            detail[v] = detail[v] + upper.offsets.at(v) * upper.opacity;
        }
    } else {
        SculptLayer& lower = stack->layers[m_index - 1];
        if (!lower.visible || lower.locked) {
            return false;
        }
        vertices = unite(lower.offsets.nonZeroVertices(), upper.offsets.nonZeroVertices());
        m_lowerBefore = lower;
        SparseOffsets merged(lower.offsets.vertexCount());
        for (const uint32_t v : vertices) {
            const Vec3 below = lower.offsets.at(v);
            const Vec3 above = upper.offsets.at(v);
            Vec3 sum = isNonZero(below) ? below * lower.opacity : Vec3{};
            if (isNonZero(above)) {
                sum = isNonZero(below) ? sum + above * upper.opacity : above * upper.opacity;
            }
            merged.write(v) = sum;
        }
        lower.offsets = std::move(merged);
        lower.opacity = 1.0f;
    }
    m_upper = std::move(stack->layers[m_index]);
    stack->layers.erase(stack->layers.begin() + static_cast<std::ptrdiff_t>(m_index));
    refresh(std::move(vertices));
    return true;
}

void MergeLayerDownCommand::undo() {
    std::vector<uint32_t> vertices = std::move(m_changed); // the merge's vertices (begin() clears the list)
    LayerStack* stack = begin();
    if (stack == nullptr || !m_upper) {
        return;
    }
    if (m_index == 0) {
        std::vector<Vec3>& detail = MultiresUndoAccess::detail(*m_mesh, m_level);
        for (std::size_t i = 0; i < vertices.size(); ++i) {
            detail[vertices[i]] = m_detailBefore[i];
        }
        m_detailBefore.clear();
        m_detailBefore.shrink_to_fit();
    } else {
        stack->layers[m_index - 1] = std::move(*m_lowerBefore);
        m_lowerBefore.reset();
    }
    stack->layers.insert(stack->layers.begin() + static_cast<std::ptrdiff_t>(m_index), std::move(*m_upper));
    m_upper.reset();
    refresh(std::move(vertices));
}

std::size_t MergeLayerDownCommand::byteSize() const {
    return sizeof(*this) + commonBytes() + layerBytes(m_upper) + layerBytes(m_lowerBefore) +
           m_detailBefore.capacity() * sizeof(Vec3);
}

// ---- Properties ---------------------------------------------------------------------

LayerPropertyCommand::LayerPropertyCommand(MultiresMesh& mesh, std::size_t level, uint32_t id,
                                           LayerProperty property, Value after, std::string label)
    : LayerCommand(mesh, level, std::move(label)), m_id(id), m_property(property), m_after(std::move(after)) {
}

std::unique_ptr<LayerPropertyCommand> LayerPropertyCommand::opacity(MultiresMesh& mesh, std::size_t level,
                                                                    uint32_t id, float value) {
    Value after;
    after.opacity = std::clamp(value, -1.0f, 1.0f);
    return std::unique_ptr<LayerPropertyCommand>(
        new LayerPropertyCommand(mesh, level, id, LayerProperty::Opacity, std::move(after), "Layer opacity"));
}

std::unique_ptr<LayerPropertyCommand> LayerPropertyCommand::visible(MultiresMesh& mesh, std::size_t level,
                                                                    uint32_t id, bool value) {
    Value after;
    after.flag = value;
    return std::unique_ptr<LayerPropertyCommand>(new LayerPropertyCommand(
        mesh, level, id, LayerProperty::Visible, std::move(after), value ? "Show layer" : "Hide layer"));
}

std::unique_ptr<LayerPropertyCommand> LayerPropertyCommand::locked(MultiresMesh& mesh, std::size_t level,
                                                                   uint32_t id, bool value) {
    Value after;
    after.flag = value;
    return std::unique_ptr<LayerPropertyCommand>(new LayerPropertyCommand(
        mesh, level, id, LayerProperty::Locked, std::move(after), value ? "Lock layer" : "Unlock layer"));
}

std::unique_ptr<LayerPropertyCommand> LayerPropertyCommand::rename(MultiresMesh& mesh, std::size_t level,
                                                                   uint32_t id, std::string name) {
    Value after;
    after.name = std::move(name);
    return std::unique_ptr<LayerPropertyCommand>(
        new LayerPropertyCommand(mesh, level, id, LayerProperty::Name, std::move(after), "Rename layer"));
}

LayerPropertyCommand::Value LayerPropertyCommand::read(const SculptLayer& layer) const {
    Value value;
    switch (m_property) {
    case LayerProperty::Opacity: value.opacity = layer.opacity; break;
    case LayerProperty::Visible: value.flag = layer.visible; break;
    case LayerProperty::Locked: value.flag = layer.locked; break;
    case LayerProperty::Name: value.name = layer.name; break;
    }
    return value;
}

bool LayerPropertyCommand::same(const Value& a, const Value& b) const {
    switch (m_property) {
    case LayerProperty::Opacity: return a.opacity == b.opacity;
    case LayerProperty::Visible:
    case LayerProperty::Locked: return a.flag == b.flag;
    case LayerProperty::Name: return a.name == b.name;
    }
    return true;
}

void LayerPropertyCommand::apply(SculptLayer& layer, const Value& value) {
    switch (m_property) {
    case LayerProperty::Opacity: {
        layer.opacity = value.opacity;
        refresh(layerInfluence(layer)); // nothing while hidden
        break;
    }
    case LayerProperty::Visible:
        layer.visible = value.flag;
        refresh(layer.offsets.nonZeroVertices());
        break;
    case LayerProperty::Locked: layer.locked = value.flag; break;
    case LayerProperty::Name: layer.name = value.name; break;
    }
}

bool LayerPropertyCommand::redo() {
    LayerStack* stack = begin();
    SculptLayer* layer = stack != nullptr ? stack->find(m_id) : nullptr;
    if (layer == nullptr) {
        return false;
    }
    if (!m_applied) {
        m_before = read(*layer);
        if (same(m_before, m_after)) {
            return false; // nothing to record
        }
        m_applied = true;
    }
    apply(*layer, m_after);
    return true;
}

void LayerPropertyCommand::undo() {
    LayerStack* stack = begin();
    if (SculptLayer* layer = stack != nullptr ? stack->find(m_id) : nullptr) {
        apply(*layer, m_before);
    }
}

std::size_t LayerPropertyCommand::byteSize() const {
    return sizeof(*this) + commonBytes() + m_before.name.capacity() + m_after.name.capacity();
}

} // namespace cumadh
