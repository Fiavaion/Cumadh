#pragma once

// Cumadh's check box indicator, drawn the same way everywhere (.claude/rules/
// accessibility.md: 3:1 for UI components, "no colour-only cues"): plain QCheckBoxes and
// item-view check boxes through CheckIndicatorStyle, and check boxes on selected list
// rows through ItemDelegate (item_delegate.h), which passes the view's colours from
// before the selection.
//
// The box sits on `base` (the background it is drawn on is filled with it around the
// box, so a selection fill or a window colour does not touch the outline):
//   - unchecked: outlined in `outline`, 1.5 device-independent pixels wide;
//   - checked: filled with `fill` and ticked in black or white, whichever contrasts more
//     with `fill` (selectionText, at least 4.58:1);
//   - partly checked: the same with a dash.
// Callers pass the palette's Text as the outline (4.5:1 or more against Base in every
// shipped scheme) and selectionFill (Highlight held to 3:1 against Base) as the fill.
//
// Why not the style's own box: the Windows 11 style draws an unchecked box with a
// #a5a5a5-ish outline (2.2:1 on its #f3f3f3 window, below 3:1), and its checked box is
// the accent colour with a tick of the Segoe Fluent Icons font that it animates per
// widget; in Cumadh's builds the tick did not show, so a checked box read as an empty
// accent square.

#include <QColor>
#include <QProxyStyle>
#include <QRect>

class QPainter;

namespace cumadh::app {

void drawCheckIndicator(QPainter* painter, const QRect& area, Qt::CheckState state, const QColor& base,
                        const QColor& outline, const QColor& fill);

// The application's style: the platform's, with check box indicators (PE_IndicatorCheckBox,
// PE_IndicatorItemViewItemCheck) drawn by drawCheckIndicator from the option's palette.
// Install once, right after the QApplication is created (main.cpp).
class CheckIndicatorStyle final : public QProxyStyle {
    Q_OBJECT

  public:
    using QProxyStyle::QProxyStyle;

    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget = nullptr) const override;
};

} // namespace cumadh::app
