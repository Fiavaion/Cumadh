#pragma once

// The item delegate for every item view in Cré (lists and tables): a selection and a
// keyboard focus frame that stand out in every style and colour scheme
// (.claude/rules/accessibility.md: 3:1 for UI indicators, 4.5:1 for text; "a visible
// focus indicator on every focusable widget").
//
// Some styles mark the selection with a fill barely different from the background:
// Windows 11 draws #f5f5f5 on #ffffff (1.09:1), the same as its hover fill, and #393939
// on #2d2d2d (1.19:1) in the dark scheme. This delegate fills a selected cell with the
// palette's Highlight colour instead, made darker or lighter only when needed to reach
// 3:1 against the view's Base colour, and draws its text in black or white, whichever
// reaches 4.5:1 on that fill. Unselected cells, hover included, are left to the style,
// so hover stays faint and clearly different from the selection.
//
// A check box in a selected cell is drawn by the delegate, on the view's Base colour: a
// box outlined in the view's text colour, filled with the selection fill and marked
// with a tick in black or white when checked (a dash when partly checked). The style's
// own box is not used there: the Windows 11 style fills a checked box with the accent
// colour, which is the selection fill, and in Cré's builds its tick (a glyph of the
// Segoe Fluent Icons font, animated per view) did not show in the panels, so on a
// selected row a checked box read as an empty one (cre --smoke-stamps measures the
// tick, check_box_checks.h). Unselected rows keep the style's box.
//
// The same style draws no focus frame on the current item of a focused view, so Tab
// into a list showed nothing. The delegate draws its own, in every style: a frame
// inside the current cell, in black or white, whichever contrasts more with the cell's
// fill (at least 4.58:1, see selectionText). The style's own focus rectangle is turned
// off so no style draws two.
//
// Install it on every item view with installItemDelegate(); `cre --smoke-nav` checks
// that each view has it and that focusing each view visibly changes it.

#include <QColor>
#include <QPalette>
#include <QStyledItemDelegate>

class QAbstractItemView;

namespace cre::app {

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

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
};

// Gives `view` an ItemDelegate (owned by the view).
void installItemDelegate(QAbstractItemView* view);

} // namespace cre::app
