#pragma once

// Undoable changes of an object's guide curves (core/multires/guide_curves.h, ADR-026; Cumadh
// extension, PRD M5). Drawing a curve, erasing curves and clearing them all replace the
// object's GuideCurves with another set; the command keeps both sets (curves are a few
// kilobytes, so a snapshot is simpler than a delta and as cheap). No mesh changes.

#include "core/multires/guide_curves.h"
#include "core/undo/command.h"

#include <cstddef>
#include <string>
#include <vector>

namespace cumadh {

// Core labels (English identifiers, TD-004); the app's Edit menu translates them.
inline constexpr const char* kDrawGuideCurveLabel = "Draw guide curve";
inline constexpr const char* kEraseGuideCurvesLabel = "Erase guide curves";
inline constexpr const char* kClearGuideCurvesLabel = "Clear guide curves";

class GuideCurvesCommand final : public Command {
  public:
    // `guides` is the object's set (it must outlive the command, as a mesh does). redo()
    // makes it `after`, undo() `before`; push a command whose change is already made, or
    // execute one that is not.
    GuideCurvesCommand(GuideCurves& guides, GuideCurves before, GuideCurves after, std::string label);

    const std::string& label() const override { return m_label; }
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;

    const GuideCurves& before() const { return m_before; }
    const GuideCurves& after() const { return m_after; }

  private:
    GuideCurves* m_guides;
    GuideCurves m_before;
    GuideCurves m_after;
    std::string m_label;
};

} // namespace cumadh
