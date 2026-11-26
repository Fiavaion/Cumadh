#pragma once

// Undoable level operations (MUDBOX_PARITY §7 "Levels", §11 Mesh menu "Add level,
// Delete level"; ARCHITECTURE §2.5: topology-changing operations store full snapshots).
//
// Each command keeps what its operation removes, whole and unchanged, not a copy of the
// mesh: adding a level holds the level while it is undone, deleting the highest level
// holds it while it is deleted, deleting lower levels holds those levels and the new
// base's offsets. Putting them back restores every stored array bit for bit.
//
// Level-aware history (ADR-010). Stepping between levels (Page Up/Down) is not a
// command, like a camera move: MUDBOX_PARITY does not list it as undoable, and making it
// one would bury sculpting history under navigation. Instead every command shows the
// level it concerns when undone or redone: a stroke its level (stroke_delta.h); these
// commands the level that was active before them (undo) or after them (redo).

#include "core/multires/memory_estimate.h"
#include "core/multires/multires_mesh.h"
#include "core/undo/command.h"
#include "core/undo/multires_access.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace cumadh {

class AddLevelCommand final : public Command {
  public:
    // Adds a level with mesh.addLevel(budget) when first applied.
    explicit AddLevelCommand(MultiresMesh& mesh, MemoryBudget budget = {});
    // Adds a level already built by mesh.buildNextLevel() (on a worker thread), which
    // must still sit on the current highest level.
    AddLevelCommand(MultiresMesh& mesh, MultiresLevel built);

    // The first redo()'s addLevel() result: why it was refused or failed.
    const AddLevelResult& result() const { return m_result; }

    const std::string& label() const override;
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;

  private:
    MultiresMesh* m_mesh;
    MemoryBudget m_budget;
    std::optional<MultiresLevel> m_level; // held while undone (and before a prebuilt level is added)
    bool m_applied = false;               // redo() has succeeded once
    bool m_wasCurrent = false;            // the level was current when undo took it
    std::size_t m_activeBefore = 0;
    AddLevelResult m_result;
};

class DeleteHighestLevelCommand final : public Command {
  public:
    explicit DeleteHighestLevelCommand(MultiresMesh& mesh) : m_mesh(&mesh) {}

    const std::string& label() const override;
    bool redo() override; // false on a mesh with only its base
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;

  private:
    MultiresMesh* m_mesh;
    std::optional<MultiresLevel> m_level; // held while deleted
    bool m_wasCurrent = false;
    std::size_t m_activeBefore = 0;
};

class DeleteLowerLevelsCommand final : public Command {
  public:
    explicit DeleteLowerLevelsCommand(MultiresMesh& mesh) : m_mesh(&mesh) {}

    const std::string& label() const override;
    bool redo() override; // false while the base is active
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;

  private:
    MultiresMesh* m_mesh;
    std::optional<LowerLevels> m_lower; // held while deleted
};

} // namespace cumadh
