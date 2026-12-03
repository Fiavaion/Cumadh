#include "app/status_bar.h"

#include <QFontMetrics>
#include <QPaintEvent>
#include <QPainter>
#include <QSizeGrip>
#include <QStyle>
#include <QStyleOption>

#include <algorithm>

namespace cumadh::app {
namespace {

// QStatusBar's own margins around the message.
constexpr int kLeftMargin = 6;
constexpr int kRightMargin = 12;
constexpr int kGap = 2; // between the message and the first permanent widget

// The tool line takes at most this share of the bar's width (percent), and never needs more
// than its own text.
constexpr int kSummaryShare = 40;
constexpr int kSummaryMargin = 4; // each side
// Parts are dropped in this order (indexes into the parts): stencil, stamp, mirror.
constexpr int kDropOrder[] = {2, 1, 3};

} // namespace

ToolSummary::ToolSummary(QWidget* parent) : QLabel(parent) {
    setObjectName(QStringLiteral("status.tool"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
}

void ToolSummary::setParts(const QStringList& parts) {
    m_parts = parts; // the indexes kDropOrder names
    const QString whole = fullText();
    setText(whole);
    setAccessibleName(tr("Tool settings: %1").arg(whole));
    setToolTip(whole);
    updateGeometry();
    update();
}

int ToolSummary::availableWidth() const { return std::max(0, width() - 2 * kSummaryMargin); }

QString ToolSummary::join(const QStringList& parts) {
    QStringList present;
    for (const QString& part : parts) {
        if (!part.isEmpty()) {
            present << part;
        }
    }
    return present.join(separator());
}

QString ToolSummary::shownText() const {
    const QFontMetrics metrics = fontMetrics();
    const int room = availableWidth();
    QStringList kept = m_parts;
    for (const int drop : kDropOrder) {
        if (metrics.horizontalAdvance(join(kept)) <= room) {
            break;
        }
        if (drop < kept.size()) {
            kept[drop].clear();
        }
    }
    return metrics.elidedText(join(kept), Qt::ElideRight, room);
}

QSize ToolSummary::sizeHint() const {
    // At most its share of the bar (the bar sets the maximum width as it resizes).
    return {fontMetrics().horizontalAdvance(fullText()) + 2 * kSummaryMargin + 2,
            QLabel::sizeHint().height()};
}

QSize ToolSummary::minimumSizeHint() const {
    return {40, QLabel::minimumSizeHint().height()}; // never holds the bar wider
}

void ToolSummary::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setPen(palette().windowText().color());
    painter.drawText(QRect(kSummaryMargin, 0, availableWidth(), height()),
                     Qt::AlignLeading | Qt::AlignVCenter | Qt::TextSingleLine, shownText());
}

void ToolSummary::resizeEvent(QResizeEvent* event) {
    QLabel::resizeEvent(event);
    const bool elided = shownText() != fullText();
    setToolTip(fullText()); // always: the elided line is read whole here
    setAccessibleDescription(elided ? fullText() : QString());
}

StatusBar::StatusBar(QWidget* parent) : QStatusBar(parent) {
    connect(this, &QStatusBar::messageChanged, this, &StatusBar::updateTexts);
    updateTexts();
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
    if (auto* summary = findChild<ToolSummary*>(QString(), Qt::FindDirectChildrenOnly)) {
        summary->setMaximumWidth(width() * kSummaryShare / 100); // its share of the bar
    }
    updateTexts();
}

void StatusBar::updateTexts() {
    // The whole message in the tooltip when it is elided. Screen readers (UI Automation's
    // Name and Full Description) get the whole message whether elided or not: the bar draws
    // it itself, so no child label carries it.
    const QString message = currentMessage();
    const bool elided = shownText() != message;
    setToolTip(elided ? message : QString());
    setAccessibleName(message.isEmpty() ? tr("Status bar") : message);
    setAccessibleDescription(elided ? message : QString());
}

} // namespace cumadh::app
