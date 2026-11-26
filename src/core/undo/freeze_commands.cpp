#include "core/undo/freeze_commands.h"

#include "core/mesh/freeze_mask.h"
#include "core/mesh/mesh.h"
#include "core/multires/multires_mesh.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <numeric>
#include <utility>

namespace cumadh {
namespace {

const char* labelOf(FreezeOperation operation) {
    switch (operation) {
    case FreezeOperation::Invert: return "Invert freeze";
    case FreezeOperation::Clear: return "Clear freeze";
    case FreezeOperation::Curvature: return "Freeze by curvature";
    case FreezeOperation::Border: return "Freeze border";
    }
    return "Freeze";
}

} // namespace

// ---- FreezeDelta ------------------------------------------------------------------------

FreezeDelta::FreezeDelta(MultiresMesh& mesh, std::size_t level, std::vector<uint32_t> vertices,
                         std::vector<float> before, std::vector<float> after, std::string label)
    : m_mesh(&mesh), m_level(level), m_vertices(std::move(vertices)), m_before(std::move(before)),
      m_after(std::move(after)), m_label(std::move(label)) {}

bool FreezeDelta::redo() {
    write(m_after);
    return true;
}

void FreezeDelta::undo() { write(m_before); }

void FreezeDelta::write(std::span<const float> values) {
    // Shown first, like a stroke (stroke_delta.h): the user sees the mask change.
    std::string error;
    if (!m_mesh->setActiveLevel(m_level, &error)) {
        spdlog::error("undo: cannot show level {} to restore its freeze mask: {}", m_level, error);
        return;
    }
    m_mesh->setFreeze(m_level, m_vertices, values);
}

std::size_t FreezeDelta::byteSize() const {
    return sizeof(FreezeDelta) + m_vertices.capacity() * sizeof(uint32_t) +
           (m_before.capacity() + m_after.capacity()) * sizeof(float);
}

void FreezeDelta::collectChanges(std::vector<MeshChange>& out) const {
    out.push_back(MeshChange{m_mesh, m_level, m_vertices, false});
}

std::unique_ptr<Command> FreezeDelta::coalescedWith(const Command& newer) const {
    const auto* other = dynamic_cast<const FreezeDelta*>(&newer);
    if (other == nullptr || other->m_mesh != m_mesh || other->m_level != m_level) {
        return nullptr;
    }
    // Both vertex lists are ascending: merge them.
    std::vector<uint32_t> vertices;
    std::vector<float> before;
    std::vector<float> after;
    std::size_t i = 0;
    std::size_t j = 0;
    const std::size_t oldCount = m_vertices.size();
    const std::size_t newCount = other->m_vertices.size();
    while (i < oldCount || j < newCount) {
        const bool takeOld = j == newCount || (i < oldCount && m_vertices[i] <= other->m_vertices[j]);
        const bool takeNew = i == oldCount || (j < newCount && other->m_vertices[j] <= m_vertices[i]);
        if (takeOld && takeNew) { // both: oldest before, newest after
            vertices.push_back(m_vertices[i]);
            before.push_back(m_before[i++]);
            after.push_back(other->m_after[j++]);
        } else if (takeOld) {
            vertices.push_back(m_vertices[i]);
            before.push_back(m_before[i]);
            after.push_back(m_after[i++]);
        } else {
            vertices.push_back(other->m_vertices[j]);
            before.push_back(other->m_before[j]);
            after.push_back(other->m_after[j++]);
        }
    }
    return std::make_unique<FreezeDelta>(*m_mesh, m_level, std::move(vertices), std::move(before),
                                         std::move(after), m_label);
}

// ---- FreezeRecorder ---------------------------------------------------------------------

bool FreezeRecorder::beginStroke(std::size_t level) {
    if (m_recording || level >= m_mesh.levelCount()) {
        return false;
    }
    m_level = level;
    m_recording = true;
    const std::size_t words = (m_mesh.level(level).positions.size() + 63) / 64;
    if (m_seen.size() != words) {
        m_seen.assign(words, 0);
    }
    return true;
}

void FreezeRecorder::recordBefore(std::span<const uint32_t> vertices) {
    if (!m_recording) {
        return;
    }
    const Mesh& level = m_mesh.level(m_level);
    for (const uint32_t v : vertices) {
        if (v >= level.positions.size()) {
            continue;
        }
        uint64_t& word = m_seen[v / 64];
        const uint64_t bit = uint64_t{1} << (v % 64);
        if ((word & bit) != 0) {
            continue; // its value before the stroke is kept
        }
        word |= bit;
        m_touched.push_back(v);
        m_before.push_back(freezeAt(level, v));
    }
}

std::unique_ptr<FreezeDelta> FreezeRecorder::endStroke(std::string label) {
    if (!m_recording) {
        return nullptr;
    }
    m_recording = false;
    for (const uint32_t v : m_touched) {
        m_seen[v / 64] = 0;
    }
    std::vector<std::size_t> order(m_touched.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(),
              [this](std::size_t a, std::size_t b) { return m_touched[a] < m_touched[b]; });
    const Mesh& level = m_mesh.level(m_level);
    std::vector<uint32_t> vertices;
    std::vector<float> before;
    std::vector<float> after;
    for (const std::size_t k : order) {
        const uint32_t v = m_touched[k];
        const float now = freezeAt(level, v);
        if (now != m_before[k]) { // only what changed: a stroke over frozen vertices records nothing
            vertices.push_back(v);
            before.push_back(m_before[k]);
            after.push_back(now);
        }
    }
    m_touched.clear();
    m_before.clear();
    if (vertices.empty()) {
        return nullptr;
    }
    return std::make_unique<FreezeDelta>(m_mesh, m_level, std::move(vertices), std::move(before),
                                         std::move(after), std::move(label));
}

// ---- FreezeLevelCommand -----------------------------------------------------------------

FreezeLevelCommand::FreezeLevelCommand(MultiresMesh& mesh, std::size_t level, FreezeOperation operation,
                                       float threshold)
    : m_mesh(&mesh), m_level(level), m_operation(operation), m_threshold(threshold),
      m_label(labelOf(operation)) {}

FreezeLevelCommand::~FreezeLevelCommand() = default;

std::size_t FreezeLevelCommand::changedCount() const { return m_delta ? m_delta->vertices().size() : 0; }

bool FreezeLevelCommand::redo() {
    if (m_delta) {
        return m_delta->redo();
    }
    if (m_level >= m_mesh->levelCount()) {
        return false;
    }
    const Mesh& level = m_mesh->level(m_level);
    std::vector<float> mask;
    switch (m_operation) {
    case FreezeOperation::Invert: mask = invertedFreeze(level); break;
    case FreezeOperation::Clear: mask.assign(level.positions.size(), 0.0f); break;
    case FreezeOperation::Curvature: mask = curvatureFreeze(level, m_threshold); break;
    case FreezeOperation::Border: mask = borderFreeze(level); break;
    }
    std::vector<uint32_t> vertices;
    std::vector<float> before;
    std::vector<float> after;
    for (uint32_t v = 0; v < mask.size(); ++v) {
        const float old = freezeAt(level, v);
        if (mask[v] != old) {
            vertices.push_back(v);
            before.push_back(old);
            after.push_back(mask[v]);
        }
    }
    if (vertices.empty()) {
        return false; // nothing to change (UndoStack::execute drops the command)
    }
    m_delta = std::make_unique<FreezeDelta>(*m_mesh, m_level, std::move(vertices), std::move(before),
                                            std::move(after), m_label);
    return m_delta->redo();
}

void FreezeLevelCommand::undo() {
    if (m_delta) {
        m_delta->undo();
    }
}

std::size_t FreezeLevelCommand::byteSize() const {
    return sizeof(FreezeLevelCommand) + (m_delta ? m_delta->byteSize() : 0);
}

void FreezeLevelCommand::collectChanges(std::vector<MeshChange>& out) const {
    if (m_delta) {
        m_delta->collectChanges(out);
    }
}

} // namespace cumadh
