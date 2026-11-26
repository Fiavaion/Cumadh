// `cumadh --smoke-nav`'s steps for MUDBOX_PARITY §8 Tab (Next Tool Tray) and the length units
// preference (PRD M6; length_units.h), in the real application: see smoke_nav.h.

#include "app/dock_panels.h"
#include "app/length_spin_box.h"
#include "app/length_units.h"
#include "app/main_window.h"
#include "app/smoke_nav.h"
#include "app/viewport/vulkan_viewport.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDockWidget>
#include <QDoubleSpinBox>

#include <cmath>

namespace cumadh::app {
namespace {

void settle() {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
}

} // namespace

void NavigationSmokeTest::buildPanelSteps() {
    const auto tray = [this](const char* name) {
        return m_window->findChild<QDockWidget*>(QString::fromLatin1(name));
    };
    const auto front = [tray]() -> QString {
        QDockWidget* sculpt = tray("dock.sculptTools");
        QDockWidget* paint = tray("dock.paintTools");
        if (sculpt == nullptr || paint == nullptr) {
            return QStringLiteral("none");
        }
        if (panelOnScreen(sculpt) == panelOnScreen(paint)) {
            return QStringLiteral("both or neither");
        }
        return panelOnScreen(sculpt) ? QStringLiteral("Sculpt Tools") : QStringLiteral("Paint Tools");
    };
    const auto unmoved = [](const Camera& a, const Camera& b) {
        return a.distance == b.distance && a.yaw == b.yaw && a.pitch == b.pitch
                   ? QString()
                   : QStringLiteral("the camera moved");
    };

    // In a panel, Tab moves the keyboard focus and leaves the trays alone (no trap, no theft).
    m_steps.push_back(
        {QStringLiteral("tab-in-panel"),
         [this] {
             m_trayProblem.clear();
             auto* fieldOfView = m_window->findChild<QDoubleSpinBox*>(QStringLiteral("camera.fieldOfView"));
             m_window->activateWindow();
             // The Camera panel shares its place with Layers: to the front first.
             showPanel(m_window->findChild<QDockWidget*>(QStringLiteral("dock.camera")));
             settle();
             fieldOfView->setFocus(Qt::TabFocusReason);
             settle();
             m_trayBefore = QApplication::focusWidget();
             key(Qt::Key_Tab, Qt::NoModifier);
             settle();
         },
         [this, front, unmoved](const Camera& a, const Camera& b) -> QString {
             if (m_directTriggers > 0) {
                 return {}; // the window is not active: keys cannot reach a panel
             }
             if (m_trayBefore.isNull() ||
                 m_trayBefore->objectName() != QStringLiteral("camera.fieldOfView")) {
                 return QStringLiteral("the Camera panel's field of view did not take the focus");
             }
             if (QApplication::focusWidget() == m_trayBefore) {
                 return QStringLiteral("Tab in the Camera panel did not move the focus");
             }
             if (front() != QStringLiteral("Sculpt Tools")) {
                 return QStringLiteral("Tab in a panel changed the tool tray to %1").arg(front());
             }
             return unmoved(a, b);
         },
         Picture::Any});
    // In the viewport, Tab brings the next tray to the front (§8) and keeps the focus there.
    m_steps.push_back({QStringLiteral("tab-next-tool-tray"),
                       [this] {
                           m_window->centralWidget()->setFocus(Qt::OtherFocusReason);
                           settle();
                           key(Qt::Key_Tab, Qt::NoModifier);
                           settle();
                       },
                       [front, unmoved](const Camera& a, const Camera& b) -> QString {
                           if (front() != QStringLiteral("Paint Tools")) {
                               return QStringLiteral("Tab in the viewport left %1 in front").arg(front());
                           }
                           return unmoved(a, b);
                       },
                       Picture::Any});
    m_steps.push_back({QStringLiteral("tab-tool-tray-again"),
                       [this] {
                           key(Qt::Key_Tab, Qt::NoModifier);
                           settle();
                       },
                       [front](const Camera&, const Camera&) -> QString {
                           return front() == QStringLiteral("Sculpt Tools")
                                      ? QString()
                                      : QStringLiteral("a second Tab left %1 in front").arg(front());
                       },
                       Picture::Any});
    // Ctrl+Tab leaves the viewport for the panels (the way out while Tab is the tray key).
    m_steps.push_back(
        {QStringLiteral("ctrl-tab-leaves-viewport"),
         [this] {
             m_window->centralWidget()->setFocus(Qt::OtherFocusReason);
             settle();
             if (m_directTriggers == 0) {
                 key(Qt::Key_Tab, Qt::ControlModifier);
             }
             settle();
         },
         [this](const Camera&, const Camera&) -> QString {
             if (m_directTriggers > 0) {
                 return {};
             }
             QWidget* focus = QApplication::focusWidget();
             return focus != nullptr && focus != m_window->centralWidget() && panelOf(focus) != nullptr
                        ? QString()
                        : QStringLiteral("Ctrl+Tab did not move the focus from the viewport to a "
                                         "panel");
         },
         Picture::Any});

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

} // namespace cumadh::app
