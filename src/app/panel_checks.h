#pragma once

// Panels and the keyboard, checked on the real window by `cumadh --smoke-nav`
// (dock_panels.h; .claude/rules/accessibility.md "logical tab order, no traps"; M3
// review B1):
//   - every Windows > <panel> command shows its panel on screen, in front of its tab group,
//     with the keyboard focus on a control inside it;
//   - from there, Tab (all the way round the window's focus order) only ever lands on
//     widgets that are on screen: shown, with a visible region, and not covered by
//     another widget at that point. A panel behind another tab is off screen, so none
//     of its controls may be reached.
// The panels' visibility, their tabs in front and the focus are restored afterwards.

#include <QStringList>

namespace cumadh::app {

class MainWindow;

void checkPanelKeyboard(MainWindow* window, QStringList& notes, QStringList& failures);

} // namespace cumadh::app
