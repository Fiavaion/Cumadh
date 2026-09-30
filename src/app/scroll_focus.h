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

namespace cre::app {

void keepFocusInView(QScrollArea* area);

} // namespace cre::app
