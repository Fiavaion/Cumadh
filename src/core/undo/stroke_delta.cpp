#include "core/undo/stroke_delta.h"

#include "core/multires/multires_mesh.h"
#include "core/undo/multires_access.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <numeric>
#include <utility>

namespace cumadh {

StrokeDelta::StrokeDelta(MultiresMesh& mesh, std::size_t level, std::vector<uint32_t> vertices,
                         std::vector<Vec3> before, std::vector<Vec3> after, std::string label, uint32_t layer)
    : m_mesh(&mesh), m_level(level), m_layer(layer), m_vertices(std::move(vertices)),
      m_before(std::move(before)), m_after(std::move(after)), m_label(std::move(label)) {}

bool StrokeDelta::redo() {
    write(m_after);
    return true;
}

void StrokeDelta::undo() { write(m_before); }

void StrokeDelta::write(std::span<const Vec3> values) {
    // The level must be current for its smoothed positions and frames to be the ones the
    // offsets were written in; showing it makes it so.
    std::string error;
    if (!m_mesh->setActiveLevel(m_level, &error)) {
        spdlog::error("undo: cannot show level {} to restore a stroke: {}", m_level, error);
        return;
    }
    MultiresUndoAccess::writeStoredValues(*m_mesh, m_level, m_layer, m_vertices, values);
}

// The label is not counted: brush names fit in the string object itself (small-string
// storage), which sizeof already covers.
std::size_t StrokeDelta::byteSize() const {
    return sizeof(StrokeDelta) + m_vertices.capacity() * sizeof(uint32_t) +
           (m_before.capacity() + m_after.capacity()) * sizeof(Vec3);
}

void StrokeDelta::collectChanges(std::vector<MeshChange>& out) const {
    out.push_back(MeshChange{m_mesh, m_level, m_vertices, false});
}

std::unique_ptr<Command> StrokeDelta::coalescedWith(const Command& newer) const {
    const auto* stroke = dynamic_cast<const StrokeDelta*>(&newer);
    if (stroke == nullptr || stroke->m_mesh != m_mesh || stroke->m_level != m_level ||
        stroke->m_layer != m_layer) {
        return nullptr;
    }
    // Both vertex lists are ascending: merge them.
    std::vector<uint32_t> vertices;
    std::vector<Vec3> before;
    std::vector<Vec3> after;
    std::size_t i = 0;
    std::size_t j = 0;
    const std::size_t oldCount = m_vertices.size();
    const std::size_t newCount = stroke->m_vertices.size();
    while (i < oldCount || j < newCount) {
        const bool takeOld = j == newCount || (i < oldCount && m_vertices[i] <= stroke->m_vertices[j]);
        const bool takeNew = i == oldCount || (j < newCount && stroke->m_vertices[j] <= m_vertices[i]);
        if (takeOld && takeNew) { // both: oldest before, newest after
            vertices.push_back(m_vertices[i]);
            before.push_back(m_before[i++]);
            after.push_back(stroke->m_after[j++]);
        } else if (takeOld) {
            vertices.push_back(m_vertices[i]);
            before.push_back(m_before[i]);
            after.push_back(m_after[i++]);
        } else {
            vertices.push_back(stroke->m_vertices[j]);
            before.push_back(stroke->m_before[j]);
            after.push_back(stroke->m_after[j++]);
        }
    }
    vertices.shrink_to_fit();
    before.shrink_to_fit();
    after.shrink_to_fit();
    return std::make_unique<StrokeDelta>(*m_mesh, m_level, std::move(vertices), std::move(before),
                                         std::move(after), m_label, m_layer);
}

bool StrokeRecorder::beginStroke(std::size_t level, uint32_t layer) {
    if (m_recording || level >= m_mesh.levelCount() || !m_mesh.isCurrent(level)) {
        return false;
    }
    if (layer != kBaseDetail &&
        (level == 0 || layerWriteRefusal(m_mesh.layers(level), layer) != LayerRefusal::None)) {
        return false;
    }
    m_level = level;
    m_layer = layer;
    m_recording = true;
    const std::size_t words = (m_mesh.level(level).positions.size() + 63) / 64;
    if (m_seen.size() != words) {
        m_seen.assign(words, 0);
    }
    return true;
}

void StrokeRecorder::recordBefore(std::span<const uint32_t> vertices) {
    if (!m_recording) {
        return;
    }
    const std::size_t count = m_mesh.level(m_level).positions.size();
    for (const uint32_t v : vertices) {
        if (v >= count) {
            continue;
        }
        uint64_t& word = m_seen[v / 64];
        const uint64_t bit = uint64_t{1} << (v % 64);
        if ((word & bit) != 0) {
            continue; // seen earlier in this stroke: its value before the stroke is kept
        }
        word |= bit;
        m_touched.push_back(v);
        m_before.push_back(MultiresUndoAccess::storedValue(m_mesh, m_level, v, m_layer));
    }
}

std::unique_ptr<StrokeDelta> StrokeRecorder::endStroke(std::string label) {
    if (!m_recording) {
        return nullptr;
    }
    m_recording = false;
    for (const uint32_t v : m_touched) {
        m_seen[v / 64] = 0; // clears only the words this stroke dirtied
    }
    if (m_touched.empty()) {
        return nullptr;
    }

    // Ascending vertex order, so deltas merge linearly and changes read in order.
    std::vector<std::size_t> order(m_touched.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(),
              [this](std::size_t a, std::size_t b) { return m_touched[a] < m_touched[b]; });
    std::vector<uint32_t> vertices(order.size());
    std::vector<Vec3> before(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        vertices[i] = m_touched[order[i]];
        before[i] = m_before[order[i]];
    }
    m_touched.clear();
    m_before.clear();

    // setPositions stored canonical finals (multires_access.h), so the stored values
    // now are the ones redo must write back.
    std::vector<Vec3> after(vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        after[i] = MultiresUndoAccess::storedValue(m_mesh, m_level, vertices[i], m_layer);
    }
    return std::make_unique<StrokeDelta>(m_mesh, m_level, std::move(vertices), std::move(before),
                                         std::move(after), std::move(label), m_layer);
}

} // namespace cumadh
