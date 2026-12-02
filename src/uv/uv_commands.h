#pragma once

// Undo records for Auto UV (PRD M5; CLAUDE.md "All mesh edits go through the undo system";
// ADR-010 pattern, ADR-025).
//
//   AutoUvCommand      replaces an object's UVs: the base's new UVs and every level's UVs
//                      derived from them (MultiresMesh::setBaseUvs). It keeps the base's
//                      UVs before and after; the levels' are recomputed from them, which
//                      gives the same bits as before (subdivision is a function of the base
//                      UVs and the topology), so undo and redo are bit-exact while holding
//                      only base-sized arrays. The GPU must upload the shown level again
//                      (MeshChange::topology: its display vertices split at UV seams).
//   UvControlsCommand  sets one of an object's painted control masks (protect, attract,
//                      seams; core/scene/uv_controls.h) to new values, keeping the old.
//
// Helpers for painting the controls with the Freeze brush (ADR-025: the masks reuse the
// freeze mask's brush, overlay and level mapping):
//   maskFromFreeze      a mask over the base's vertices from a level's freeze mask (base
//                       vertex v is vertex v of every level, subdivision.h)
//   loadMaskIntoFreeze  the base level's freeze set to a mask, as an undoable FreezeDelta,
//                       to see and repaint a stored mask

#include "core/math/vec.h"
#include "core/scene/uv_controls.h"
#include "core/undo/command.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cumadh {
class MultiresMesh;
}

namespace cumadh::uv {

class AutoUvCommand final : public Command {
  public:
    // `uvs`: one per base corner (unwrap()'s result).
    AutoUvCommand(MultiresMesh& mesh, std::vector<Vec2> uvs);

    const std::string& label() const override { return m_label; }
    // False, with nothing changed, if the UVs do not fit the base (it changed meanwhile).
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;

  private:
    MultiresMesh* m_mesh;
    std::vector<Vec2> m_before;
    std::vector<Vec2> m_after;
    bool m_recorded = false; // m_before holds the UVs from before the first redo()
    std::string m_label = "Auto UV";
};

enum class UvMask : uint8_t { Protect, Attract, Seams, Density };

std::vector<float>& maskOf(UvControls& controls, UvMask mask);
const std::vector<float>& maskOf(const UvControls& controls, UvMask mask);
// "Set protect", "Set attract", "Set seams", "Clear protect", ... (core labels, English).
std::string maskLabel(UvMask mask, bool clear);

class UvControlsCommand final : public Command {
  public:
    // `after` empty clears the mask.
    UvControlsCommand(UvControls& controls, UvMask mask, std::vector<float> after, bool clear);

    const std::string& label() const override { return m_label; }
    // False if nothing would change.
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>&) const override {}

  private:
    UvControls* m_controls;
    UvMask m_mask;
    std::vector<float> m_before;
    std::vector<float> m_after;
    std::string m_label;
};

// Level `level`'s freeze mask over the base's vertices, or empty if the level has none.
std::vector<float> maskFromFreeze(const MultiresMesh& mesh, std::size_t level);

// The base level's freeze mask set to `mask` (one value per base vertex), as a command
// (a FreezeDelta, label "Load ... into freeze"), or null if nothing would change.
std::unique_ptr<Command> loadMaskIntoFreeze(MultiresMesh& mesh, std::span<const float> mask, UvMask which);

} // namespace cumadh::uv
