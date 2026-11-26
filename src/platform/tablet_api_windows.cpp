// Windows: Qt 6 reads pens through Windows Ink (WM_POINTER) by default; its Windows
// native interface switches the running application to Wintab (wintab32.dll) and back.
// Qt 6.11's windows platform plugin no longer accepts the Qt 5 "nowmpointer" option.

#include "platform/tablet_api.h"

#include <QGuiApplication>

// QNativeInterface::Private::QWindowsApplication is declared in Qt's private headers.
#include <private/qguiapplication_p.h>

namespace cumadh::platform {
namespace {

QNativeInterface::Private::QWindowsApplication* windowsApplication() {
    if (qGuiApp == nullptr) {
        return nullptr;
    }
    return qGuiApp->nativeInterface<QNativeInterface::Private::QWindowsApplication>();
}

} // namespace

bool tabletApiSelectable() { return true; }

TabletApi setTabletApi(TabletApi api) {
    if (auto* app = windowsApplication()) {
        app->setWinTabEnabled(api == TabletApi::Wintab); // false if wintab32.dll is missing
    }
    return activeTabletApi();
}

TabletApi activeTabletApi() {
    const auto* app = windowsApplication();
    return app != nullptr && app->isWinTabEnabled() ? TabletApi::Wintab : TabletApi::WindowsInk;
}

} // namespace cumadh::platform
