#include "core/undo/guide_commands.h"

#include <utility>

namespace cumadh {
namespace {

std::size_t heldBytes(const GuideCurves& guides) {
    std::size_t bytes = guides.curves.capacity() * sizeof(GuideCurve);
    for (const GuideCurve& curve : guides.curves) {
        bytes += curve.points.capacity() * sizeof(SurfaceAnchor);
    }
    return bytes;
}

} // namespace

GuideCurvesCommand::GuideCurvesCommand(GuideCurves& guides, GuideCurves before, GuideCurves after,
                                       std::string label)
    : m_guides(&guides), m_before(std::move(before)), m_after(std::move(after)), m_label(std::move(label)) {}

bool GuideCurvesCommand::redo() {
    *m_guides = m_after;
    return true;
}

void GuideCurvesCommand::undo() { *m_guides = m_before; }

std::size_t GuideCurvesCommand::byteSize() const {
    return sizeof(*this) + m_label.capacity() + heldBytes(m_before) + heldBytes(m_after);
}

void GuideCurvesCommand::collectChanges(std::vector<MeshChange>& /*out*/) const {} // no mesh changes

} // namespace cumadh
