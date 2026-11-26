#include "app/colour_button.h"

#include <QColorDialog>
#include <QPainter>
#include <QPixmap>

#include <algorithm>
#include <cmath>

namespace cumadh::app {
namespace {

float encode(float c) {
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

float decode(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

} // namespace

QColor displayColour(Vec3 linear) {
    return QColor::fromRgbF(encode(linear.x), encode(linear.y), encode(linear.z));
}

Vec3 linearColour(const QColor& display) {
    return {decode(display.redF()), decode(display.greenF()), decode(display.blueF())};
}

ColourButton::ColourButton(const QString& name, QWidget* parent) : QPushButton(parent), m_name(name) {
    setAccessibleName(name);
    setToolTip(tr("Choose the %1").arg(name.toLower()));
    connect(this, &QPushButton::clicked, this, &ColourButton::pick);
    setColour(m_colour);
}

void ColourButton::setColour(Vec3 linear) {
    m_colour = linear;
    const QColor shown = displayColour(linear);
    const int side = fontMetrics().height();
    QPixmap swatch(side, side);
    swatch.fill(shown);
    QPainter painter(&swatch);
    painter.setPen(
        palette().color(QPalette::ButtonText)); // a frame: the swatch's edge is visible on any button
    painter.drawRect(0, 0, side - 1, side - 1);
    setIcon(QIcon(swatch));
    setIconSize(swatch.size());
    setText(shown.name(QColor::HexRgb).toUpper());
    setAccessibleDescription(tr("%1, sRGB %2").arg(m_name, text()));
}

void ColourButton::pick() {
    const QColor chosen = QColorDialog::getColor(displayColour(m_colour), this, m_name);
    if (chosen.isValid()) {
        setColour(linearColour(chosen));
        emit colourPicked(m_colour);
    }
}

} // namespace cumadh::app
