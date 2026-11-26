#include "core/undo/level_commands.h"

#include <spdlog/spdlog.h>

#include <utility>

namespace cumadh {
namespace {

// Shows `index` after a level command, re-smoothing stale levels up to it.
void show(MultiresMesh& mesh, std::size_t index) {
    std::string error;
    if (!mesh.setActiveLevel(index, &error)) {
        spdlog::error("undo: cannot show level {}: {}", index, error);
    }
}

std::size_t heldBytes(const std::optional<MultiresLevel>& level) {
    return level ? MultiresUndoAccess::levelBytes(*level) : 0;
}

void wholeMesh(const MultiresMesh* mesh, std::vector<MeshChange>& out) {
    out.push_back(MeshChange{mesh, mesh->activeLevel(), {}, true});
}

} // namespace

// ---- Add level ---------------------------------------------------------------

AddLevelCommand::AddLevelCommand(MultiresMesh& mesh, MemoryBudget budget) : m_mesh(&mesh), m_budget(budget) {}

AddLevelCommand::AddLevelCommand(MultiresMesh& mesh, MultiresLevel built)
    : m_mesh(&mesh), m_level(std::move(built)) {}

const std::string& AddLevelCommand::label() const {
    static const std::string text = "Add level";
    return text;
}

bool AddLevelCommand::redo() {
    if (!m_applied) {
        m_activeBefore = m_mesh->activeLevel();
        if (m_level) {
            if (!m_mesh->isCurrent(m_mesh->highestLevel())) {
                m_result.error = "the level was built on a highest level that has changed since";
                return false;
            }
            m_mesh->commitLevel(std::move(*m_level));
            m_level.reset();
            show(*m_mesh, m_mesh->highestLevel());
            m_result.status = AddLevelStatus::Added;
        } else {
            m_result = m_mesh->addLevel(m_budget);
            if (m_result.status != AddLevelStatus::Added) {
                return false;
            }
        }
        m_applied = true;
        return true;
    }
    MultiresUndoAccess::restoreHighestLevel(*m_mesh, std::move(*m_level), m_wasCurrent);
    m_level.reset();
    show(*m_mesh, m_mesh->highestLevel());
    return true;
}

void AddLevelCommand::undo() {
    m_wasCurrent = m_mesh->isCurrent(m_mesh->highestLevel());
    m_level = MultiresUndoAccess::takeHighestLevel(*m_mesh);
    show(*m_mesh, m_activeBefore);
}

std::size_t AddLevelCommand::byteSize() const { return sizeof(AddLevelCommand) + heldBytes(m_level); }

void AddLevelCommand::collectChanges(std::vector<MeshChange>& out) const { wholeMesh(m_mesh, out); }

// ---- Delete highest level ------------------------------------------------------

const std::string& DeleteHighestLevelCommand::label() const {
    static const std::string text = "Delete highest level";
    return text;
}

bool DeleteHighestLevelCommand::redo() {
    if (m_mesh->levelCount() <= 1) {
        return false;
    }
    m_activeBefore = m_mesh->activeLevel();
    m_wasCurrent = m_mesh->isCurrent(m_mesh->highestLevel());
    m_level = MultiresUndoAccess::takeHighestLevel(*m_mesh);
    return true;
}

void DeleteHighestLevelCommand::undo() {
    MultiresUndoAccess::restoreHighestLevel(*m_mesh, std::move(*m_level), m_wasCurrent);
    m_level.reset();
    show(*m_mesh, m_activeBefore);
}

std::size_t DeleteHighestLevelCommand::byteSize() const {
    return sizeof(DeleteHighestLevelCommand) + heldBytes(m_level);
}

void DeleteHighestLevelCommand::collectChanges(std::vector<MeshChange>& out) const { wholeMesh(m_mesh, out); }

// ---- Delete lower levels -------------------------------------------------------

const std::string& DeleteLowerLevelsCommand::label() const {
    static const std::string text = "Delete lower levels";
    return text;
}

bool DeleteLowerLevelsCommand::redo() {
    if (m_mesh->activeLevel() == 0) {
        return false;
    }
    m_lower = MultiresUndoAccess::takeLowerLevels(*m_mesh);
    return true;
}

void DeleteLowerLevelsCommand::undo() {
    MultiresUndoAccess::restoreLowerLevels(*m_mesh, std::move(*m_lower));
    m_lower.reset();
}

std::size_t DeleteLowerLevelsCommand::byteSize() const {
    std::size_t bytes = sizeof(DeleteLowerLevelsCommand);
    if (m_lower) {
        bytes +=
            m_lower->levels.capacity() * sizeof(MultiresLevel) + m_lower->smoothed.capacity() * sizeof(Vec3) +
            m_lower->frames.capacity() * sizeof(TangentFrame) + m_lower->detail.capacity() * sizeof(Vec3);
        for (const MultiresLevel& level : m_lower->levels) {
            bytes += MultiresUndoAccess::levelBytes(level);
        }
    }
    return bytes;
}

void DeleteLowerLevelsCommand::collectChanges(std::vector<MeshChange>& out) const { wholeMesh(m_mesh, out); }

} // namespace cumadh
