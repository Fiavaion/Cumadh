#pragma once

// The single-key hotkeys after a click in a panel, checked on the real window through Qt's
// platform input path (QA 2026-10 B1; MUDBOX_PARITY §8; widget_keys.h): a mouse click on a
// Sculpt Tools tray button, which takes the keyboard focus as a click does, then B, W and X
// as the platform delivers keys must reach their hotkeys (Adjust Brush Size armed, the
// wireframe toggled, the X mirror toggled) and start no stroke; digits and letters typed
// into a clicked spin box (the Properties panel's brush size) must go into the box, not to the
// hotkeys (1..9 camera bookmarks, B), and Page Up/Down from its clicked Strength slider must
// step the level. Run by runUiChecks (smoke_ui_checks.h); the tutorial smoke's step 2 drives the same
// click, B and a drag end to end.

#include <QString>
#include <QStringList>

class QToolButton;
class QWidget;

namespace cumadh::app {

class MainWindow;

// The Sculpt Tools tray button for the brush command `actionId` ("brush.sculpt"), or null.
QToolButton* trayButton(MainWindow* window, const QString& actionId);

// Makes `widget`'s window the active one as the platform does when a user clicks into it
// (scripted runs need not have the system's focus), then clicks the middle of `widget` with
// the left button through Qt's platform input path, so focus moves as for a real click.
void clickLikeUser(QWidget* widget);

// Presses and releases `key` in the focus window as the platform delivers keys, so Qt's
// shortcut map and the focused widget's key filters decide where it goes.
void pressLikeUser(int key, const QString& text, Qt::KeyboardModifiers modifiers = Qt::NoModifier);

void checkHotkeysAfterPanelClick(MainWindow* window, QStringList& notes, QStringList& failures);

} // namespace cumadh::app
