#pragma once

// A spin box for a world-space length (length_units.h): it holds the length in scene units
// (centimetres) and shows and takes it in the unit chosen in Preferences, with that unit as
// its suffix. When the unit changes, the same length is shown again in the new unit; the
// stored length is never rounded by the display, so switching units and back leaves it
// exactly as it was.
//
// Use length() and setLength() (scene units), and lengthChanged() for edits; value() and
// setValue() are in the shown unit.

#include "app/length_units.h"

#include <QDoubleSpinBox>

namespace cumadh::app {

class LengthSpinBox final : public QDoubleSpinBox {
    Q_OBJECT

  public:
    // `minimum`, `maximum` and `decimals` are for centimetres.
    LengthSpinBox(double minimum, double maximum, int decimals, QWidget* parent = nullptr);

    double length() const { return m_length; }
    // Shows `length` (scene units) without emitting lengthChanged.
    void setLength(double length);
    // The unit shown (the application's, LengthUnits, unless a test sets another).
    LengthUnit unit() const { return m_unit; }
    void setUnit(LengthUnit unit);

  signals:
    // The user (or setValue) changed the length, in scene units.
    void lengthChanged(double length);

  private:
    // Sets up the range, decimals and suffix for `unit` and shows the length in it.
    void showIn(LengthUnit unit);

    double m_minimum;
    double m_maximum;
    int m_decimals;
    double m_length = 0.0;
    LengthUnit m_unit = LengthUnit::Centimetres;
    bool m_showing = false; // the shown value is being set from m_length
};

} // namespace cumadh::app
