#include "app/tool_tile.h"

#include "app/colour_theme.h"

#include <QAction>
#include <QActionEvent>
#include <QFont>
#include <QFontMetrics>
#include <QKeySequence>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <algorithm>

namespace cumadh::app {
namespace {

constexpr int kPadding = 7;    // above the image and either side of the label
constexpr int kLabelGap = 4;   // between the image and the label
constexpr int kBorder = 2;     // the active tile's border
constexpr int kFocusInset = 3; // the keyboard focus frame, inside the border
constexpr int kFocusWidth = 2;
constexpr int kCorner = 4;

QFont boldFont(const QFont& font) {
    QFont bold(font);
    bold.setBold(true);
    return bold;
}

} // namespace

ToolTile::ToolTile(QAction* action, const QString& thumbnailPath, QWidget* parent) : QToolButton(parent) {
    setDefaultAction(action);
    setToolButtonStyle(Qt::ToolButtonTextOnly);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFocusPolicy(Qt::StrongFocus); // a Tab stop, pressed with Space
    setAttribute(Qt::WA_Hover);
    if (!thumbnailPath.isEmpty()) {
        m_thumbnail = QPixmap(thumbnailPath); // null if missing or unreadable
    }
    refreshText();
}

QString ToolTile::label() const {
    return defaultAction() != nullptr ? defaultAction()->text().remove(QLatin1Char('&')) : text();
}

QString ToolTile::tipText() const {
    const QAction* action = defaultAction();
    if (action == nullptr) {
        return label();
    }
    const QString key = action->shortcut().toString(QKeySequence::NativeText);
    QString tip = key.isEmpty() ? tr("%1 (no hotkey)").arg(label()) : tr("%1 (%2)").arg(label(), key);
    if (!action->statusTip().isEmpty()) {
        tip += QLatin1Char('\n') + action->statusTip();
    }
    return tip;
}

void ToolTile::refreshText() {
    setToolTip(tipText());
    setAccessibleName(label());
    if (defaultAction() != nullptr) {
        setAccessibleDescription(defaultAction()->statusTip());
    }
}

void ToolTile::actionEvent(QActionEvent* event) {
    QToolButton::actionEvent(event); // copies the action's own tooltip, so ours comes after
    refreshText();
}

QSize ToolTile::sizeHint() const {
    const QFontMetrics bold(boldFont(font())); // the active tile's label is the widest
    const int width = std::max(kImageSize + 2 * kPadding, bold.horizontalAdvance(label()) + 2 * kPadding);
    return {width, kPadding + kImageSize + kLabelGap + bold.height() + kPadding};
}

void ToolTile::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QPalette::ColorGroup group = !isEnabled()       ? QPalette::Disabled
                                       : isActiveWindow() ? QPalette::Active
                                                          : QPalette::Inactive;
    const QPalette& pal = palette();
    const bool active = isChecked();
    const QColor window = pal.color(group, QPalette::Window);
    const QColor ink = pal.color(group, QPalette::WindowText);

    // The tile's own background: nothing at rest, a faint fill under the pointer, the calm tint
    // when it is the active tool.
    const QRectF tile = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QColor fill = window;
    if (active) {
        fill = calmFill(pal, group, QPalette::Window, QPalette::WindowText);
    } else if (isDown()) {
        fill = pal.color(group, QPalette::Mid);
    } else if (underMouse()) {
        fill = pal.color(group, QPalette::Midlight);
    }
    if (fill != window) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(tile, kCorner, kCorner);
    }
    if (active) {
        // A border in the accent, held to 3:1 against the window and the tint it encloses.
        QPen border(accentIndicator(pal, group, {window, fill}), kBorder);
        border.setJoinStyle(Qt::MiterJoin);
        painter.setPen(border);
        painter.setBrush(Qt::NoBrush);
        const qreal half = kBorder / 2.0;
        painter.drawRoundedRect(QRectF(rect()).adjusted(half, half, -half, -half), kCorner, kCorner);
    }

    // The image above, the label under it; a tile without an image centres its label.
    QFont font = this->font();
    font.setBold(active);
    painter.setFont(font);
    const QFontMetrics metrics(font);
    const int labelWidth = width() - 2 * kPadding;
    const QString text = metrics.elidedText(label(), Qt::ElideRight, labelWidth);
    painter.setPen(ink);
    if (hasThumbnail()) {
        const qreal ratio = devicePixelRatioF();
        if (m_scaled.isNull() || m_scaledRatio != ratio) {
            const int side = static_cast<int>(kImageSize * ratio + 0.5);
            m_scaled = m_thumbnail.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            m_scaled.setDevicePixelRatio(ratio);
            m_scaledRatio = ratio;
        }
        const QRect image((width() - kImageSize) / 2, kPadding, kImageSize, kImageSize);
        painter.setOpacity(isEnabled() ? 1.0 : 0.4);
        painter.drawPixmap(image.topLeft(), m_scaled);
        painter.setOpacity(1.0);
        painter.drawText(QRect(kPadding, kPadding + kImageSize + kLabelGap, labelWidth, metrics.height()),
                         Qt::AlignHCenter | Qt::AlignTop, text);
    } else {
        painter.drawText(QRect(kPadding, 0, labelWidth, height()), Qt::AlignCenter, text);
    }

    if (hasFocus()) {
        QPen frame(ink, kFocusWidth);
        frame.setJoinStyle(Qt::MiterJoin);
        painter.setPen(frame);
        painter.setBrush(Qt::NoBrush);
        const qreal inset = kFocusInset + kFocusWidth / 2.0;
        painter.drawRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset));
    }
}

} // namespace cumadh::app
