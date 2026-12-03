#include "app/item_delegate.h"

#include "app/check_indicator.h"
#include "app/colour_contrast.h"
#include "app/colour_theme.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QPainter>
#include <QPen>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QWidget>

#include <algorithm>

namespace cumadh::app {
namespace {

constexpr double kIndicatorRatio = 3.0; // WCAG 2.2 non-text contrast
constexpr float kLightnessStep = 0.05f;

QPalette::ColorGroup colorGroup(QStyle::State state) {
    if (!(state & QStyle::State_Enabled)) {
        return QPalette::Disabled;
    }
    return (state & QStyle::State_Active) ? QPalette::Active : QPalette::Inactive;
}

} // namespace

QColor selectionFill(const QPalette& palette, QPalette::ColorGroup group) {
    const QColor base = palette.color(group, QPalette::Base);
    QColor fill = palette.color(group, QPalette::Highlight).toHsl();
    // Move away from the background: darker on a background that black contrasts with
    // more than white does (relative luminance above about 0.18), lighter otherwise.
    // Twenty steps of 0.05 cover the whole lightness range, so this ends at black or
    // white at worst.
    const bool lightBase = contrastRatio(base, QColor(Qt::black)) >= contrastRatio(base, QColor(Qt::white));
    const float direction = lightBase ? -1.0f : 1.0f;
    for (int step = 0; step < 20 && contrastRatio(fill, base) < kIndicatorRatio; ++step) {
        const float lightness = std::clamp(fill.lightnessF() + direction * kLightnessStep, 0.0f, 1.0f);
        fill.setHslF(fill.hslHueF(), fill.hslSaturationF(), lightness); // hue -1 (grey) is kept
    }
    return fill.toRgb();
}

QColor selectionText(const QColor& fill) {
    const QColor black(Qt::black);
    const QColor white(Qt::white);
    // Any colour reaches at least 4.58:1 against black or white.
    return contrastRatio(black, fill) >= contrastRatio(white, fill) ? black : white;
}

void ItemDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                         const QModelIndex& index) const {
    QStyleOptionViewItem item(option);
    initStyleOption(&item, index);
    const QPalette viewPalette = item.palette; // before the selection's text colours
    const QStyle::State state = item.state;
    const QPalette::ColorGroup group = colorGroup(state);
    const bool selected = state & QStyle::State_Selected;
    // The fill the focus frame is drawn on.
    QColor background = item.palette.color(group, QPalette::Base);
    item.state &= ~QStyle::State_HasFocus; // this delegate draws the focus frame

    if (selected) {
        // Calm (UI overhaul P10): a muted tint with the view's own text colour on it, and a bar in
        // the accent at the row's start as the 3:1 indicator, so the selection is a shape as well as
        // a colour and the eye has somewhere to rest.
        const QColor base = item.palette.color(group, QPalette::Base);
        const QColor text = item.palette.color(group, QPalette::Text);
        background = calmFill(item.palette, group, QPalette::Base, QPalette::Text);
        painter->fillRect(item.rect, background);
        if (index.column() == 0) {
            painter->fillRect(
                QRect(item.rect.left(), item.rect.top(), kSelectionBarWidth, item.rect.height()),
                accentIndicator(item.palette, group, {base, background}));
        }
        // Let the style draw the rest as an unselected, unhovered cell in the chosen
        // text colour: its own selection and hover fills would cover this one.
        item.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver);
        item.backgroundBrush = Qt::NoBrush;
        for (const QPalette::ColorRole role :
             {QPalette::Text, QPalette::WindowText, QPalette::HighlightedText}) {
            item.palette.setColor(role, text);
        }
    } else if (item.backgroundBrush.style() == Qt::SolidPattern) {
        background = item.backgroundBrush.color();
    }
    const QWidget* widget = item.widget;
    QStyle* style = widget != nullptr ? widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &item, painter, widget);
    if (selected && (item.features & QStyleOptionViewItem::HasCheckIndicator)) {
        // Over the style's box: this delegate's own (see the header).
        const QRect check = style->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &item, widget);
        drawCheckIndicator(painter, check, item.checkState, viewPalette.color(group, QPalette::Base),
                           viewPalette.color(group, QPalette::Text), selectionFill(viewPalette, group));
    }

    if (state & QStyle::State_HasFocus) {
        // A frame inside the cell with a gap of the cell's fill around it, so it reads
        // as a frame both on a selection fill and next to the view's background.
        painter->save();
        QPen pen(selectionText(background), kFocusFrameWidth);
        pen.setJoinStyle(Qt::MiterJoin);
        painter->setPen(pen);
        painter->setBrush(Qt::NoBrush);
        const qreal inset = kFocusFrameGap + kFocusFrameWidth / 2.0;
        painter->drawRect(QRectF(option.rect).adjusted(inset, inset, -inset, -inset));
        painter->restore();
    }
}

void installItemDelegate(QAbstractItemView* view) { view->setItemDelegate(new ItemDelegate(view)); }

} // namespace cumadh::app
