#pragma once

// Which operating-system tablet API delivers pen input (RESEARCH §3.8, PRD M1/M6
// "Preferences: tablet API choice", MUDBOX_PARITY §1 Tablet preferences tab).
//
// Qt reads pen input through the platform's own API; Cumadh never talks to a tablet
// driver itself. Only Windows has a choice:
//   Windows Ink  WM_POINTER messages, Qt 6's default on Windows. Works with any pen that
//                has a Windows Ink driver (Wacom, Huion, XP-Pen, Surface).
//   Wintab       the older Wacom API, through wintab32.dll, which the tablet maker's
//                driver installs. Qt switches to it at run time through its Windows
//                native interface (QWindowsApplication::setWinTabEnabled); without
//                wintab32.dll the switch fails and Windows Ink stays in use.
// macOS (NSEvent pressure and tilt; Apple Pencil through Sidecar) and Linux (XInput2 on
// X11, the tablet protocol on Wayland) always use the system API.
//
// This header is Qt-free; the implementation needs a running QGuiApplication, so it
// lives in cumadh_platform_gui, which only the application links.

#include <string_view>

namespace cumadh::platform {

enum class TabletApi {
    SystemDefault, // the only API on macOS and Linux
    WindowsInk,
    Wintab,
};

// True where the user can choose between tablet APIs (Windows).
bool tabletApiSelectable();

// Makes the running application read pens through `api`, where there is a choice.
// Call after the QGuiApplication exists. Returns the API in effect afterwards, which
// differs from `api` when Wintab cannot be loaded.
TabletApi setTabletApi(TabletApi api);

// The API in effect: Wintab or Windows Ink on Windows, SystemDefault elsewhere.
TabletApi activeTabletApi();

// Stable identifiers for the preference file ("system", "ink", "wintab").
std::string_view tabletApiId(TabletApi api);
TabletApi tabletApiFromId(std::string_view id); // unknown ids give SystemDefault

} // namespace cumadh::platform
