#include "app/status_bar.h"

#include <QFontMetrics>
#include <QPaintEvent>
#include <QPainter>
#include <QSizeGrip>
#include <QStyle>
#include <QStyleOption>

#include <algorithm>

namespace cre::app {
namespace {

// QStatusBar's own margins around the message.
constexpr int kLeftMargin = 6;
constexpr int kRightMargin = 12;
constexpr int kGap = 2; // between the message and the first permanent widget

} // namespace

StatusBar::StatusBar(QWidget* parent) : QStatusBar(parent) {
    connect(this, &QStatusBar::messageChanged, this, &StatusBar::updateToolTip);
}

QRect StatusBar::messageArea() const {
    // While a message shows, QStatusBar hides its normal widgets: the visible children are the
    // permanent ones (and the size grip).
    const bool rtl = layoutDirection() == Qt::RightToLeft;
    int left = kLeftMargin;
    int right = width() - kRightMargin;
    for (const QWidget* child : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (!child->isVisible() || child->isWindow()) {
            continue;
        }
        const int gap = qobject_cast<const QSizeGrip*>(child) != nullptr ? 0 : kGap;
        if (rtl) {
            left = std::max(left, child->geometry().right() + 1 + gap);
        } else {
            right = std::min(right, child->x() - gap);
        }
    }
    return {left, 0, std::max(0, right - left), height()};
}

QString StatusBar::shownText() const {
    return fontMetrics().elidedText(currentMessage(), Qt::ElideRight, messageArea().width());
}

void StatusBar::paintEvent(QPaintEvent* event) {
    if (currentMessage().isEmpty()) {
        QStatusBar::paintEvent(event); // the normal widgets, as Qt draws them
        return;
    }
    // As QStatusBar draws a message (the panel, the permanent widgets' frames, the text),
    // with the text elided instead of clipped.
    QPainter painter(this);
    QStyleOption panel;
    panel.initFrom(this);
    style()->drawPrimitive(QStyle::PE_PanelStatusBar, &panel, &painter, this);
    for (QWidget* child : findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (!child->isVisible() || child->isWindow() || qobject_cast<QSizeGrip*>(child) != nullptr) {
            continue;
        }
        const QRect frame = child->geometry().adjusted(-2, -1, 2, 1);
        if (event->rect().intersects(frame)) {
            QStyleOption item(0);
            item.rect = frame;
            item.palette = palette();
            item.state = QStyle::State_None;
            style()->drawPrimitive(QStyle::PE_FrameStatusBarItem, &item, &painter, child);
        }
    }
    painter.setPen(palette().windowText().color());
    painter.drawText(messageArea(), Qt::AlignLeading | Qt::AlignVCenter | Qt::TextSingleLine, shownText());
}

void StatusBar::resizeEvent(QResizeEvent* event) {
    QStatusBar::resizeEvent(event);
    updateToolTip();
}

void StatusBar::updateToolTip() {
    // The whole message when it is elided (also read by screen readers as the bar's tooltip).
    const QString message = currentMessage();
    setToolTip(shownText() == message ? QString() : message);
}

} // namespace cre::app
