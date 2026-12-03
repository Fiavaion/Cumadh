#pragma once

// Keyboard-only operation of the Properties panel's Falloff curve editor (curve_editor.h), run by
// `cumadh --smoke-nav` with the other UI checks (smoke_ui_checks.h;
// .claude/rules/accessibility.md "operable by keyboard alone ... no traps"): key
// presses sent through Qt's event path select, move, add and delete points, the edits
// reach the current brush, screen readers get a value change and the description
// follows, the Preset list says Custom after an edit and names a preset the curve
// equals, and Tab leaves the editor past its last point (Shift+Tab past its first).
// With an output directory it saves the focused editor as curve_editor_keyboard.png.

#include <QString>
#include <QStringList>

namespace cumadh::app {

class MainWindow;

void checkCurveEditorKeyboard(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                              QStringList& failures);

// The falloff curve's preview disc shows the weight as grey levels, white for full weight
// and black for none, in whichever colour theme is in effect (it was inverted in the Light
// theme, QA 2026-10). Returns a failure or an empty string; `note` gets the measurement.
QString checkFalloffPreview(MainWindow* window, QString& note);

} // namespace cumadh::app
