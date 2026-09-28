#pragma once

// Paints selected rows of an item view with a strong fill, in every style and colour
// scheme (.claude/rules/accessibility.md: 3:1 for UI indicators, 4.5:1 for text).
//
// Some styles mark the selection with a fill barely different from the background:
// Windows 11 draws #f5f5f5 on #ffffff (1.09:1), the same as its hover fill, and #393939
// on #2d2d2d (1.19:1) in the dark scheme. This delegate fills a selected cell with the
// palette's Highlight colour instead, made darker or lighter only when needed to reach
// 3:1 against the view's Base colour, and draws its text in black or white, whichever
// reaches 4.5:1 on that fill. Unselected cells, hover included, are left to the style,
// so hover stays faint and clearly different from the selection. The style still draws
// the text, icon and focus frame of a selected cell.

#include <QColor>
#include <QPalette>
#include <QStyledItemDelegate>

namespace cre::app {

// The selection fill for `group`: Highlight, adjusted to reach 3:1 against Base.
QColor selectionFill(const QPalette& palette, QPalette::ColorGroup group);

// Black or white, whichever contrasts more with `fill`.
QColor selectionText(const QColor& fill);

class SelectionDelegate final : public QStyledItemDelegate {
    Q_OBJECT

  public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
};

} // namespace cre::app
