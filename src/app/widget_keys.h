#pragma once

// Keeps keys that operate a focused control (Space, Enter, arrows, typing) with that
// control instead of the viewport's single-key hotkeys (Space, A, F, W, 1..9).
//
// Qt tries window shortcuts before a focused widget sees the key, so without this a
// focused button in a dock could not be pressed with Space, the standard keyboard
// activation (.claude/rules/accessibility.md). Keys with Ctrl, Alt or Meta still reach
// the hotkey system, so commands stay reachable from anywhere.

class QWidget;

namespace cre::app {

// Installs the filter on every focusable descendant of `root` that exists now.
void keepKeysForWidgets(QWidget* root);

} // namespace cre::app
