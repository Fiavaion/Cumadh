#pragma once

// Keeps keys that operate a focused control (Space, Enter, arrows, typing) with that
// control instead of the viewport's single-key hotkeys (Space, A, F, W, 1..9).
//
// Qt tries window shortcuts before a focused widget sees the key, so without this a
// focused button in a dock could not be pressed with Space, the standard keyboard
// activation (.claude/rules/accessibility.md). Keys with Ctrl, Alt or Meta still reach
// the hotkey system, so commands stay reachable from anywhere.

class QLabel;
class QWidget;

namespace cre::app {

// Installs the filter on every focusable descendant of `root` that exists now.
void keepKeysForWidgets(QWidget* root);

// Makes a read-only label a Tab stop, so keyboard and screen-reader users can reach and
// read it, with a visible focus frame in the highlight colour: a focused QLabel shows
// only a text caret otherwise (LESSON-UI-004). Use it for every label that takes focus.
void makeKeyboardReadable(QLabel* label);
// True if makeKeyboardReadable() set up `label` (for the UI smoke checks).
bool hasFocusFrame(const QLabel* label);

} // namespace cre::app
