#pragma once

// Checks of the quick popup (quick_popup.h) and Find Command (command_search.h) on the real window,
// run by `cumadh --smoke-nav` after the keyboard checks (smoke_ui_checks.h):
//
//   quick popup     its command opens it with the focus on Size; a Size change there shows in the
//                   Properties panel's Size box and in the brush, and the reverse; Esc and its own
//                   key close it and the focus goes back to the viewport; Shift+Space typed into the
//                   viewport (through Qt's platform key path and the hotkey map, not a slot call)
//                   opens it and does not toggle Orthographic (Space); its Alt letters are unique
//   Find Command    "reset lay" lists Windows > Layout > Reset Layout first, with its key as
//                   remapped, and Enter runs it; "smooth" and Enter selects the Smooth brush; a
//                   stamp's name and Enter gives the brush that stamp; a command that cannot run
//                   now is listed as unavailable and Enter on it does nothing; each row's accessible
//                   name has its key; Esc closes it and the focus goes back
//   keys            Shift+Space and F3 are bound to one command each
//   leftovers       the Alt letter of a control in a collapsed Properties section expands it and
//                   focuses the control; Add to or Remove from Favourites is in the Edit menu,
//                   enabled only while a library has the focus
//
// With an `outputDirectory`, saves quick_popup.png and quick_popup_screen.png (the popup over the
// viewport, as on screen), command_search.png and command_search_screen.png.

#include <QString>
#include <QStringList>

namespace cumadh::app {

class MainWindow;

// The failures (empty when all pass); `notes` receives what was measured.
QStringList runQuickCommandChecks(MainWindow* window, const QString& outputDirectory, QStringList& notes);

} // namespace cumadh::app
