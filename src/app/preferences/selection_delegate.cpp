#include "app/preferences/selection_delegate.h"

#include "app/colour_contrast.h"

#include <QApplication>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QWidget>

#include <algorithm>

namespace cre::app {
namespace {

constexpr double kIndicatorRatio = 3.0; // WCAG 2.2 non-text contrast
constexpr float kLightnessStep = 0.05f;

} // namespace

QColor selectionFill(const QPalette& palette, QPalette::ColorGroup group) {
    const QColor base = palette.color(group, QPalette::Base);
    QColor fill = palette.color(group, QPalette::Highlight).toHsl();
    // Move the lightness away from the background's until the fill stands out. Twenty
    // steps of 0.05 cover the whole range, so this ends at black or white at worst.
    const float direction = base.lightnessF() > 0.5f ? -1.0f : 1.0f;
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

void SelectionDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                              const QModelIndex& index) const {
    QStyleOptionViewItem item(option);
    initStyleOption(&item, index);
    if (!(item.state & QStyle::State_Selected)) {
        QStyledItemDelegate::paint(painter, option, index);
        return;
    }
    const QPalette::ColorGroup group = !(item.state & QStyle::State_Enabled) ? QPalette::Disabled
                                       : (item.state & QStyle::State_Active) ? QPalette::Active
                                                                             : QPalette::Inactive;
    const QColor fill = selectionFill(item.palette, group);
    const QColor text = selectionText(fill);
    painter->fillRect(item.rect, fill);

    // Let the style draw the rest as an unselected, unhovered cell in the chosen text
    // colour: its own selection and hover fills would cover this one.
    item.state &= ~(QStyle::State_Selected | QStyle::State_MouseOver);
    item.backgroundBrush = Qt::NoBrush;
    for (const QPalette::ColorRole role : {QPalette::Text, QPalette::WindowText, QPalette::HighlightedText}) {
        item.palette.setColor(role, text);
    }
    const QWidget* widget = item.widget;
    QStyle* style = widget != nullptr ? widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &item, painter, widget);
}

} // namespace cre::app
