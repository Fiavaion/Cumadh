#pragma once

// Colours the user picks, for materials and lights (ADR-018).
//
// Materials and lights keep linear RGB (what the shader computes with); people pick and
// read colours as display (sRGB) values. A colour button shows the colour as a swatch and
// as text ("#B4B4B4"), so it is never told by colour alone (.claude/rules/accessibility.md),
// and opens the platform's colour picker on click, Space or Enter.

#include "core/math/vec.h"

#include <QColor>
#include <QPushButton>
#include <QString>

namespace cumadh::app {

// Linear RGB (clamped to 0..1) as a display colour, and back.
QColor displayColour(Vec3 linear);
Vec3 linearColour(const QColor& display);

class ColourButton final : public QPushButton {
    Q_OBJECT

  public:
    // `name`: what the colour is, for the picker's title and the accessible name.
    ColourButton(const QString& name, QWidget* parent);

    Vec3 colour() const { return m_colour; }
    // Shows `linear` (no signal).
    void setColour(Vec3 linear);

  signals:
    void colourPicked(Vec3 linear);

  private:
    void pick();

    QString m_name;
    Vec3 m_colour;
};

} // namespace cumadh::app
