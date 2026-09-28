#pragma once

// Keyboard and accessibility checks on the real widgets, run by `cre --smoke-nav`
// (.claude/rules/accessibility.md: "no keyboard traps", "a visible focus indicator on
// every focusable widget", PRD §5 "all commands reachable by keyboard").
//
// They are structural, so they need no pixels from the viewport: unique mnemonics per
// window, a focus frame on every label that takes focus, the shortcut prompt refusing
// Tab, and saved hotkeys with a conflict being repaired on load. On the Windows 11 style
// they also measure the hotkey table's selection contrast.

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
// an `outputDirectory`, the measured hotkey table is saved as hotkey_selection.png.
QStringList runUiChecks(MainWindow* window, const QString& outputDirectory, QStringList& notes);

} // namespace cre::app
