#pragma once

// Keeps the keys that operate a focused control (Space presses a button, arrows move in a
// list, typing fills a text box) with that control instead of the window's single-key
// hotkeys (MUDBOX_PARITY §8: Space, B, M, F, W, X, 1..9, Page Up...).
//
// Qt tries window shortcuts before a focused widget sees the key, so without this a
// focused button in a dock could not be pressed with Space, the standard keyboard
// activation (.claude/rules/accessibility.md). Only the keys the control uses are kept:
// a text box keeps every key it can type, a button only Space, Enter and the arrows, so
// clicking a tool tray button and pressing B still arms the brush size drag (QA 2026-10
// B1: every unmodified key was kept, and the first hotkey after a click was swallowed).
// Keys with Ctrl, Alt or Meta always reach the hotkey system, so commands stay reachable
// from anywhere.

class QKeyEvent;
class QLabel;
class QObject;
class QWidget;

namespace cumadh::app {

// Installs the filter on every focusable descendant of `root` that exists now.
void keepKeysForWidgets(QWidget* root);

// True if `widget`, focused, uses `key` itself, so a hotkey bound to that key must let it
// through: every key without Ctrl/Alt/Meta for a text box, spin box or editable combo box;
// Tab and Shift+Tab (focus moves) for every widget; for the others only the keys that
// operate them (Space and Enter press a button; arrows, Home and End move a slider or a
// list; F2 and Delete in a list; and so on). Letters and digits are never kept outside text
// boxes: a list's type-to-search gives way to the hotkeys. Page Up/Down (§8 level stepping)
// are kept only by a multi-line text box; F1 (help) and the digits by no control but a text
// box.
bool widgetTakesKey(const QWidget* widget, const QKeyEvent* key);

// Clears a spin box's selected text when the box loses the keyboard focus, whatever the
// reason (installed on the application by MainWindow). Qt keeps the selection when the focus
// goes to another window, as it does to the viewport's own window, so the box kept its accent
// highlight after a click in the viewport and read as still being edited (QA 2026-10). A
// context menu (Qt::PopupFocusReason) keeps it, for Copy.
void deselectSpinBoxesOnFocusOut(QObject* application);

// Makes a read-only label a Tab stop, so keyboard and screen-reader users can reach and
// read it, with a visible focus frame in the highlight colour: a focused QLabel shows
// only a text caret otherwise (LESSON-UI-004). Use it for every label that takes focus.
void makeKeyboardReadable(QLabel* label);
// True if makeKeyboardReadable() set up `label` (for the UI smoke checks).
bool hasFocusFrame(const QLabel* label);

} // namespace cumadh::app
