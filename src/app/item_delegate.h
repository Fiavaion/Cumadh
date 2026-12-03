#pragma once

// The item delegate for every item view in Cumadh (lists and tables): a selection and a
// keyboard focus frame that stand out in every style and colour scheme
// (.claude/rules/accessibility.md: 3:1 for UI indicators, 4.5:1 for text; "a visible
// focus indicator on every focusable widget").
//
// Some styles mark the selection with a fill barely different from the background:
// Windows 11 draws #f5f5f5 on #ffffff (1.09:1), the same as its hover fill, and #393939
// on #2d2d2d (1.19:1) in the dark scheme. A selected row is drawn here as a calm tint of
// the palette's Highlight over Base (calmFill, colour_theme.h: the view's own text colour
// stays at 4.5:1 on it) with a bar in the accent at the row's start, held to 3:1 against Base
// and the tint (accentIndicator). The bar is the indicator, a shape not only a colour, and the
// tint is no stronger than the hover fill needs to be told from. Unselected cells, hover
// included, are left to the style. (UI overhaul P10: the full saturated bar shouted with the
// active tool and the slider.)
//
// A check box in a selected cell is drawn by the delegate with Cumadh's indicator
// (check_indicator.h) from the view's colours before the selection: on the view's Base
// colour, outlined in its text colour, filled with the selection fill and ticked in
// black or white when checked. Through the style it would take the selection's text
// colour as its outline, which can be the Base colour itself. Unselected rows get the
// same indicator through the application's style (CheckIndicatorStyle).
// (cumadh --smoke-stamps measures the tick, check_box_checks.h.)
//
// The same style draws no focus frame on the current item of a focused view, so Tab
// into a list showed nothing. The delegate draws its own, in every style: a frame
// inside the current cell, in black or white, whichever contrasts more with the cell's
// fill (at least 4.58:1, see selectionText). The style's own focus rectangle is turned
// off so no style draws two.
//
// Install it on every item view with installItemDelegate(); `cumadh --smoke-nav` checks
// that each view has it and that focusing each view visibly changes it.

#include <QColor>
#include <QPalette>
#include <QStyledItemDelegate>

class QAbstractItemView;

namespace cumadh::app {

// The selection fill for `group`: Highlight, adjusted to reach 3:1 against Base.
QColor selectionFill(const QPalette& palette, QPalette::ColorGroup group);

// Black or white, whichever contrasts more with `fill`.
QColor selectionText(const QColor& fill);

class ItemDelegate final : public QStyledItemDelegate {
    Q_OBJECT

  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    // Focus frame width, and its distance from the cell's edge, in device-independent
    // pixels.
    static constexpr int kFocusFrameWidth = 2;
    static constexpr int kFocusFrameGap = 2;
    // The selection's bar at the start of a row, in device-independent pixels.
    static constexpr int kSelectionBarWidth = 3;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
};

// Gives `view` an ItemDelegate (owned by the view).
void installItemDelegate(QAbstractItemView* view);

} // namespace cumadh::app
