#pragma once

// Panels (dock widgets) and the keyboard (.claude/rules/accessibility.md: "every command
// and dock control is reachable and operable by keyboard alone, in a logical tab order,
// with no traps"; WCAG 2.4.3 Focus Order, 2.4.7 Focus Visible).
//
// Two problems with Qt's dock widgets as they come:
//   - A dock behind another in a tab group is not hidden: Qt moves it outside the
//     window and keeps it "visible", so Tab walked through about twenty controls the
//     user cannot see (M3 review B1). trackPanelFocus disables the content of every
//     panel of `window` while the panel is not on screen (panelOnScreen), and enables
//     it again when its tab comes to the front, so Tab, mnemonics and shortcuts reach
//     only what is shown. The panels' own enabled states (a button disabled while a
//     level job runs) are kept: Qt restores children it did not disable itself.
//   - A dock's toggleViewAction() only shows or hides it: on a panel shown behind
//     another tab it hid the panel, and pressing it again showed it behind the tab
//     again. The Windows menu's panel commands call showPanel instead: show the panel,
//     bring its tab to the front and put the keyboard focus on its first control.
//     Windows > Close Panel calls closeFocusedPanel (the title bar's close button does the
//     same with the mouse).

class QDockWidget;
class QMainWindow;
class QWidget;

namespace cumadh::app {

// Shown, and not moved off screen behind another tab: some of it can be seen.
bool panelOnScreen(const QDockWidget* dock);

// The panel of `window` that `widget` lies in, or null.
QDockWidget* panelOf(const QWidget* widget);

// Keeps every dock widget of `window` that exists now out of the keyboard's reach while
// it is off screen (see above). Call once, after the docks are created and arranged.
void trackPanelFocus(QMainWindow* window);

// Shows `dock`, brings it to the front of its tab group and focuses its first control.
void showPanel(QDockWidget* dock);

// Closes the panel of `window` that holds the keyboard focus and gives the focus to the
// window's central widget (the viewport); does nothing when no panel has the focus.
void closeFocusedPanel(QMainWindow* window);

} // namespace cumadh::app
