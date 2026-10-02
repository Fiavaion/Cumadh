#include "app/check_indicator.h"

#include "app/item_delegate.h"

#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QStyleOption>

#include <algorithm>

namespace cre::app {
namespace {

QPalette::ColorGroup colorGroup(QStyle::State state) {
    if (!(state & QStyle::State_Enabled)) {
        return QPalette::Disabled;
    }
    return (state & QStyle::State_Active) ? QPalette::Active : QPalette::Inactive;
}

} // namespace

void drawCheckIndicator(QPainter* painter, const QRect& area, Qt::CheckState state, const QColor& base,
                        const QColor& outline, const QColor& fill) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->fillRect(area.adjusted(-1, -1, 1, 1), base);
    const qreal side = std::min(area.width(), area.height()) - 2.0;
    const QRectF box(area.center().x() - side / 2.0 + 0.5, area.center().y() - side / 2.0 + 0.5, side, side);
    const qreal radius = side / 5.0;
    const qreal stroke = std::max(1.5, side / 8.0);
    if (state == Qt::Unchecked) {
        // 1.5 pixels wide: wherever the edge falls on the pixel grid, at least one pixel
        // across it is three quarters covered (a 1-pixel line between two pixels leaves
        // two half-covered ones, a grey that stays under 3:1 on a light window).
        painter->setPen(QPen(outline, 1.5));
        painter->setBrush(base);
        painter->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
    } else {
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(box, radius, radius);
        QPen mark(selectionText(fill), stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(mark);
        painter->setBrush(Qt::NoBrush);
        if (state == Qt::Checked) {
            QPainterPath tick;
            tick.moveTo(box.left() + 0.24 * side, box.top() + 0.52 * side);
            tick.lineTo(box.left() + 0.42 * side, box.top() + 0.70 * side);
            tick.lineTo(box.left() + 0.77 * side, box.top() + 0.31 * side);
            painter->drawPath(tick);
        } else {
            painter->drawLine(QPointF(box.left() + 0.28 * side, box.center().y()),
                              QPointF(box.right() - 0.28 * side, box.center().y()));
        }
    }
    painter->restore();
}

void CheckIndicatorStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                                        QPainter* painter, const QWidget* widget) const {
    if (element != PE_IndicatorCheckBox && element != PE_IndicatorItemViewItemCheck) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;
    }
    Qt::CheckState state = Qt::Unchecked;
    if (option->state & State_On) {
        state = Qt::Checked;
    } else if (option->state & State_NoChange) {
        state = Qt::PartiallyChecked;
    }
    const QPalette::ColorGroup group = colorGroup(option->state);
    drawCheckIndicator(painter, option->rect, state, option->palette.color(group, QPalette::Base),
                       option->palette.color(group, QPalette::Text), selectionFill(option->palette, group));
}

} // namespace cre::app
