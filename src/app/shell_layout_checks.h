#pragma once

// The shell's dock arrangement and layout presets (layout_presets.h; MUDBOX_PARITY §1), run by
// `cumadh --smoke-nav` with the other UI checks (smoke_ui_checks.h):
//   - every tab group's tab bar is above its panels (owner hand test 2026-12-03: with Qt's
//     default the tabs were below, and a click on "Sculpt Tools" changed the panel above it);
//   - the tool tray is one tab group in the bottom area holding Sculpt Tools, Paint Tools,
//     Stamps, Stencils, Falloff, Brush Presets and Material; Layers, Paint Layers and Objects are
//     one group in the right column; nothing is in a left column;
//   - the Windows menu holds every panel command and Close Panel, and View none of them;
//   - Windows > Layout > Save Layout as Custom, Reset Layout and Custom round-trip: a panel moved
//     before the save goes back to the preset's place on Reset and returns on Custom.
// The window is left as the Sculpting preset arranges it.

#include <QStringList>

namespace cumadh::app {

class MainWindow;

void checkShellLayout(MainWindow* window, QStringList& notes, QStringList& failures);

} // namespace cumadh::app
