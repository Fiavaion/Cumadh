#pragma once

// Keeps keyboard focus visible in a scrolling panel (.claude/rules/accessibility.md:
// "a visible focus indicator on every focusable widget").
//
// The Sculpt Tools and Falloff panels scroll when the window is short. An Alt mnemonic
// (Alt+Y Mirror type, Alt+Z Size, Alt+G Strength ...) or Tab can move focus to a control
// that is scrolled out of sight, which a keyboard user then cannot see. After
// keepFocusInView(area), whenever focus lands on a widget inside `area` the area
// scrolls the whole widget into view where it fits (QScrollArea::ensureWidgetVisible
// would scroll only far enough to show a spin box's text cursor).

class QScrollArea;
class QWidget;

namespace cumadh::app {

void keepFocusInView(QScrollArea* area);

// `contents` in a frameless scroll area that is no Tab stop and keeps the focus in view, for
// a panel whose controls need more width than a narrow window's side column has (QA 2026-10,
// half-screen windows; main_window_layout.cpp): the panel then scrolls sideways instead of
// holding the column, and the viewport, to the controls' width. Give it to setWidget().
QScrollArea* scrollingPanel(QWidget* contents);

} // namespace cumadh::app
