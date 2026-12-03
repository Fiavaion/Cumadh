#include "app/tray_layout.h"

#include <QDockWidget>
#include <QWidget>

#include <algorithm>

namespace cumadh::app {

TrayLayout::TrayLayout(QWidget* parent, int minColumns, int maxColumns, int preferredColumns)
    : QLayout(parent), m_minColumns(std::max(1, minColumns)),
      m_maxColumns(std::max(m_minColumns, maxColumns)),
      m_preferredColumns(preferredColumns > 0 ? std::clamp(preferredColumns, m_minColumns, m_maxColumns)
                                              : m_maxColumns),
      m_columns(m_maxColumns) {}

TrayLayout::~TrayLayout() {
    while (QLayoutItem* item = takeAt(0)) {
        delete item;
    }
}

void TrayLayout::addItem(QLayoutItem* item) { m_items.append(item); }

int TrayLayout::count() const { return static_cast<int>(m_items.size()); }

QLayoutItem* TrayLayout::itemAt(int index) const { return m_items.value(index); }

QLayoutItem* TrayLayout::takeAt(int index) {
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}

Qt::Orientations TrayLayout::expandingDirections() const { return Qt::Horizontal; }

bool TrayLayout::hasHeightForWidth() const { return true; }

QSize TrayLayout::cell() const {
    QSize largest;
    for (const QLayoutItem* item : m_items) {
        if (!item->isEmpty()) {
            largest = largest.expandedTo(item->sizeHint());
        }
    }
    return largest;
}

void TrayLayout::followDock(QDockWidget* dock) {
    m_inView = dock->isVisible() && !dock->visibleRegion().isEmpty();
    // Emitted when the dock is shown or hidden, and when its tab becomes current or not.
    connect(dock, &QDockWidget::visibilityChanged, this, &TrayLayout::setInView);
}

void TrayLayout::setInView(bool inView) {
    if (inView == m_inView) {
        return;
    }
    m_inView = inView;
    invalidate();
    if (QWidget* tray = parentWidget()) {
        tray->updateGeometry();
    }
}

QSize TrayLayout::sizeFor(int columns) const {
    const QSize c = cell();
    const int gap = std::max(0, spacing());
    const int rows = (count() + columns - 1) / columns;
    const QMargins m = contentsMargins();
    return {columns * c.width() + (columns - 1) * gap + m.left() + m.right(),
            rows * c.height() + std::max(0, rows - 1) * gap + m.top() + m.bottom()};
}

int TrayLayout::columnsFor(int width) const {
    const QSize c = cell();
    const int gap = std::max(0, spacing());
    const QMargins m = contentsMargins();
    const int inner = width - m.left() - m.right();
    const int fit = c.width() > 0 ? (inner + gap) / (c.width() + gap) : m_maxColumns;
    // Balanced: the fewest rows that fit, then the fewest columns that keep those rows, so 18 tiles
    // in a width for 17 sit nine and nine, not 17 and one.
    const int widest = std::clamp(fit, m_minColumns, m_maxColumns);
    const int rows = (count() + widest - 1) / std::max(1, widest);
    return rows > 0 ? std::clamp((count() + rows - 1) / rows, m_minColumns, m_maxColumns) : widest;
}

int TrayLayout::heightForWidth(int width) const { return sizeFor(columnsFor(width)).height(); }

QSize TrayLayout::sizeHint() const { return sizeFor(m_preferredColumns); }

QSize TrayLayout::minimumSize() const {
    // Behind another tab, m_columns may be those of a narrow place the tray only passed through.
    return {sizeFor(m_minColumns).width(), sizeFor(m_inView ? m_columns : m_maxColumns).height()};
}

void TrayLayout::setGeometry(const QRect& rect) {
    QLayout::setGeometry(rect);
    const int columns = columnsFor(rect.width());
    if (columns != m_columns) {
        // The least height changes with the rows: the panel and the window lay out again.
        m_columns = columns;
        invalidate();
        if (QWidget* tray = parentWidget()) {
            tray->updateGeometry();
        }
    }
    // Every cell at the shared cell width from the left, never stretched to fill the row.
    const int gap = std::max(0, spacing());
    const QRect inner = rect.marginsRemoved(contentsMargins());
    const QSize size = cell();
    const int cellWidth = size.width();
    const int cellHeight = size.height();
    for (int i = 0; i < count(); ++i) {
        const int row = i / columns;
        const int column = i % columns;
        m_items[i]->setGeometry(QRect(inner.left() + column * (cellWidth + gap),
                                      inner.top() + row * (cellHeight + gap), cellWidth, cellHeight));
    }
}

} // namespace cumadh::app
