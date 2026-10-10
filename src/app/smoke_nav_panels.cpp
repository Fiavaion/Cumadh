// `cre --smoke-nav`'s steps for the panels: the length units preference (PRD M6;
// length_units.h) in the Camera panel, in the real application: see smoke_nav.h.

#include "app/length_spin_box.h"
#include "app/length_units.h"
#include "app/main_window.h"
#include "app/smoke_nav.h"
#include "app/viewport/vulkan_viewport.h"

#include <QCoreApplication>

#include <cmath>

namespace cre::app {

void NavigationSmokeTest::buildPanelSteps() {
    // Units: the near clip shown and typed in millimetres, stored in centimetres.
    m_steps.push_back(
        {QStringLiteral("length-units"),
         [this] {
             m_trayProblem.clear();
             auto* nearClip = m_window->findChild<LengthSpinBox*>(QStringLiteral("camera.nearClip"));
             if (nearClip == nullptr) {
                 m_trayProblem = QStringLiteral("the Camera panel has no near clip length field");
                 return;
             }
             const float stored = m_window->viewport()->camera().nearClip;
             LengthUnits::instance().setUnit(LengthUnit::Millimetres);
             if (nearClip->suffix() != lengthUnitSuffix(LengthUnit::Millimetres) ||
                 std::abs(nearClip->value() - stored * 10.0) > 0.001) {
                 m_trayProblem = QStringLiteral("in millimetres the near clip shows %1%2 for %3 cm")
                                     .arg(nearClip->value())
                                     .arg(nearClip->suffix())
                                     .arg(stored);
             }
             nearClip->setValue(5.0); // typed: 5 mm
             LengthUnits::instance().setUnit(LengthUnit::Centimetres);
             if (m_trayProblem.isEmpty() && nearClip->value() != 0.5) {
                 m_trayProblem =
                     QStringLiteral("back in centimetres the near clip shows %1").arg(nearClip->value());
             }
         },
         [this](const Camera&, const Camera& after) -> QString {
             if (!m_trayProblem.isEmpty()) {
                 return m_trayProblem;
             }
             return std::abs(after.nearClip - 0.5f) < 1e-6f
                        ? QString()
                        : QStringLiteral("5 mm typed gave a near clip of %1, not 0.5").arg(after.nearClip);
         },
         Picture::Any});
}

} // namespace cre::app
