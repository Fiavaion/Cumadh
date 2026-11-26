#include "app/length_spin_box.h"

namespace cumadh::app {

LengthSpinBox::LengthSpinBox(double minimum, double maximum, int decimals, QWidget* parent)
    : QDoubleSpinBox(parent), m_minimum(minimum), m_maximum(maximum), m_decimals(decimals),
      m_length(minimum) {
    connect(this, &QDoubleSpinBox::valueChanged, this, [this](double shown) {
        if (m_showing) {
            return;
        }
        m_length = fromDisplayLength(shown, m_unit);
        emit lengthChanged(m_length);
    });
    connect(&LengthUnits::instance(), &LengthUnits::changed, this, &LengthSpinBox::setUnit);
    showIn(LengthUnits::instance().unit());
}

void LengthSpinBox::setLength(double length) {
    m_length = length;
    m_showing = true;
    setValue(toDisplayLength(length, m_unit));
    m_showing = false;
}

void LengthSpinBox::setUnit(LengthUnit unit) {
    if (unit != m_unit) {
        showIn(unit);
    }
}

void LengthSpinBox::showIn(LengthUnit unit) {
    m_unit = unit;
    m_showing = true;
    // Decimals first: QDoubleSpinBox rounds the range and the value to them.
    setDecimals(displayDecimals(m_decimals, unit));
    setRange(toDisplayLength(m_minimum, unit), toDisplayLength(m_maximum, unit));
    setSingleStep(unit == LengthUnit::Metres ? 0.01 : 1.0);
    setSuffix(lengthUnitSuffix(unit));
    setValue(toDisplayLength(m_length, unit));
    m_showing = false;
}

} // namespace cumadh::app
