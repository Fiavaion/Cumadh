#pragma once

// WCAG 2.2 contrast (.claude/rules/accessibility.md: 4.5:1 for text, 3:1 for UI
// components and indicators). Used to pick readable selection colours and by the smoke
// checks that measure the rendered ones.

#include <QColor>

namespace cumadh::app {

// Relative luminance of an sRGB colour, 0 (black) to 1 (white).
double relativeLuminance(const QColor& colour);

// (lighter + 0.05) / (darker + 0.05): 1 for equal colours, 21 for black on white.
double contrastRatio(const QColor& a, const QColor& b);

} // namespace cumadh::app
