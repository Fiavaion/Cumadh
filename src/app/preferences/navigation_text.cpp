#include "app/preferences/navigation_text.h"

#include <QCoreApplication>
#include <QStringList>

namespace cumadh::app {

// Each string is spelled out in a translate() call so lupdate finds it.
QString describeNavAction(input::NavAction action) {
    switch (action) {
    case input::NavAction::Tumble:
        return QCoreApplication::translate("cumadh::app::NavigationText", "Tumble");
    case input::NavAction::Track: return QCoreApplication::translate("cumadh::app::NavigationText", "Track");
    case input::NavAction::Dolly: return QCoreApplication::translate("cumadh::app::NavigationText", "Dolly");
    case input::NavAction::Pivot:
        return QCoreApplication::translate("cumadh::app::NavigationText",
                                           "Set tumble pivot (tumble on object)");
    case input::NavAction::Zoom: return QCoreApplication::translate("cumadh::app::NavigationText", "Zoom");
    case input::NavAction::None: break;
    }
    return {};
}

QString describeNavInput(const input::NavBinding& binding) {
    QStringList parts;
    if (binding.modifiers & input::Ctrl) {
        parts << QCoreApplication::translate("cumadh::app::NavigationText", "Ctrl");
    }
    if (binding.modifiers & input::Alt) {
        parts << QCoreApplication::translate("cumadh::app::NavigationText", "Alt");
    }
    if (binding.modifiers & input::Shift) {
        parts << QCoreApplication::translate("cumadh::app::NavigationText", "Shift");
    }
    if (binding.modifiers & input::Meta) {
        parts << QCoreApplication::translate("cumadh::app::NavigationText", "Meta");
    }
    using input::InputKind;
    using input::MouseButton;
    QString gesture;
    if (binding.kind == InputKind::Wheel) {
        gesture = QCoreApplication::translate("cumadh::app::NavigationText", "Mouse wheel");
    } else {
        const bool drag = binding.kind == InputKind::Drag;
        switch (binding.button) {
        case MouseButton::Left:
            gesture = drag ? QCoreApplication::translate("cumadh::app::NavigationText", "Left drag")
                           : QCoreApplication::translate("cumadh::app::NavigationText", "Left click");
            break;
        case MouseButton::Middle:
            gesture = drag ? QCoreApplication::translate("cumadh::app::NavigationText", "Middle drag")
                           : QCoreApplication::translate("cumadh::app::NavigationText", "Middle click");
            break;
        case MouseButton::Right:
            gesture = drag ? QCoreApplication::translate("cumadh::app::NavigationText", "Right drag")
                           : QCoreApplication::translate("cumadh::app::NavigationText", "Right click");
            break;
        case MouseButton::None: break;
        }
    }
    parts << gesture;
    return parts.join(QLatin1Char('+'));
}

} // namespace cumadh::app
