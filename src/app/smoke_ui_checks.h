#pragma once

// Keyboard and accessibility checks on the real widgets, run by `cre --smoke-nav`
// (.claude/rules/accessibility.md: "no keyboard traps", "a visible focus indicator on
// every focusable widget", PRD §5 "all commands reachable by keyboard").
//
// They are structural, so they need no pixels from the viewport: unique mnemonics per
// window, a focus frame on every label that takes focus, the shortcut prompt refusing
// Tab, and saved hotkeys with a conflict being repaired on load. They also measure on
// screen: the hotkey table's selection in the light and the dark colour scheme (the row
// fill must reach 3:1 against an unselected row and the text 4.5:1 against the fill),
// and, for every item view Tab reaches, that focusing it draws a frame of 3:1 or more
// (item_delegate.h). The curve editor (curve_editor_checks.h) and the Sculpt Tools
// and Falloff panels (dock_checks.h) have checks of their own.

#include <QString>
#include <QStringList>

class QWidget;

namespace cre::app {

class MainWindow;

// Mnemonics (Alt+letter) used twice where both widgets can be on screen at once, as
// "Alt+F: 'File', 'Field of view'". Widgets on different pages of one QStackedWidget
// (the pages of a QTabWidget) never clash with each other.
QStringList duplicateMnemonics(QWidget* window);

// Runs every check against `window` and a Preferences dialog built from it. Returns
// the failures (empty when all pass); `notes` receives measurements for the log. With
// an `outputDirectory`, the measured hotkey table is saved as
// hotkey_selection_<scheme>_<focused|unfocused>.png and each item view as
// item_focus_<name>_<focused|unfocused>.png.
QStringList runUiChecks(MainWindow* window, const QString& outputDirectory, QStringList& notes);

} // namespace cre::app
