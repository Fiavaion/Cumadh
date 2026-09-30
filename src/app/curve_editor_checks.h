#pragma once

// Keyboard-only operation of the Falloff panel's curve editor (curve_editor.h), run by
// `cre --smoke-nav` with the other UI checks (smoke_ui_checks.h;
// .claude/rules/accessibility.md "operable by keyboard alone ... no traps"): key
// presses sent through Qt's event path select, move, add and delete points, the edits
// reach the current brush, screen readers get a value change and the description
// follows, the Preset list says Custom after an edit and names a preset the curve
// equals, and Tab leaves the editor past its last point (Shift+Tab past its first).
// With an output directory it saves the focused editor as curve_editor_keyboard.png.

#include <QString>
#include <QStringList>

namespace cre::app {

class MainWindow;

void checkCurveEditorKeyboard(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                              QStringList& failures);

} // namespace cre::app
