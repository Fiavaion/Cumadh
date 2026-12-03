#pragma once

// The shell's dock arrangement and layout presets (layout_presets.h; MUDBOX_PARITY §1), run by
// `cumadh --smoke-nav` with the other UI checks (smoke_ui_checks.h):
//   - every tab group's tab bar is above its panels (owner hand test 2026-12-03: with Qt's
//     default the tabs were below, and a click on "Sculpt Tools" changed the panel above it);
//   - the tool tray is one tab group in the bottom area holding the six panels Sculpt Tools,
//     Paint Tools, Stamps, Stencils, Brush Presets and Material (no Falloff: its curves are the
//     Properties panel's); Layers, Paint Layers and Objects are one group in the right column,
//     under Properties, which is alone at the top; the Tutorial, shown, has a place of its own
//     between them with both on screen; nothing is in a left column;
//   - Windows > Falloff Panel expands the Properties panel's Falloff section and focuses it;
//   - no dock tab label is elided at 1366 x 768 (elidedDockTabs; S1's screenshots showed
//     "Obje…" at 1920 wide);
//   - the Windows menu holds every panel command and Close Panel, and View none of them;
//   - Windows > Layout > Save Layout as Custom, Reset Layout and Custom round-trip: a panel moved
//     before the save goes back to the preset's place on Reset and returns on Custom.
// The window is left as the Sculpting preset arranges it.

#include <QString>
#include <QStringList>

class QMainWindow;

namespace cumadh::app {

class MainWindow;

void checkShellLayout(MainWindow* window, QStringList& notes, QStringList& failures);

// The Sculpt Tools and Paint Tools tiles in the colour scheme `scheme` (a name for the notes and
// screenshots; the palette in effect is what is measured): every tile has its image (all but
// Paint Mode, a command), a tooltip with its name, one line and the hotkey as it is now (checked
// by remapping and restoring), is a named Tab stop; the active tile's border is 3:1 against the
// window and its tint and the label 4.5:1 on the tint; a tile with a missing image is the
// text-only tile. With an output folder the two trays are saved as tray_sculpt_<scheme>.png and
// tray_paint_<scheme>.png.
void checkToolTiles(MainWindow* window, const QString& outputDirectory, const QString& scheme,
                    QStringList& notes, QStringList& failures);

// The visible dock tab labels of `window` that are cut short (narrower than their text), and
// any dock tab bar set to elide or without scroll buttons; empty when every label is whole.
QStringList elidedDockTabs(QMainWindow* window);

} // namespace cumadh::app
