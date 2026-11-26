#include "app/length_units.h"

#include <QCoreApplication>

#include <algorithm>

namespace cumadh::app {

double centimetresPer(LengthUnit unit) {
    switch (unit) {
    case LengthUnit::Centimetres: return 1.0;
    case LengthUnit::Millimetres: return 0.1;
    case LengthUnit::Metres: return 100.0;
    case LengthUnit::Inches: return 2.54;
    }
    return 1.0;
}

double toDisplayLength(double sceneLength, LengthUnit unit) { return sceneLength / centimetresPer(unit); }

double fromDisplayLength(double shownLength, LengthUnit unit) { return shownLength * centimetresPer(unit); }

int displayDecimals(int centimetreDecimals, LengthUnit unit) {
    switch (unit) {
    case LengthUnit::Centimetres:
    case LengthUnit::Inches: return centimetreDecimals;
    case LengthUnit::Millimetres: return std::max(0, centimetreDecimals - 1);
    case LengthUnit::Metres: return centimetreDecimals + 2;
    }
    return centimetreDecimals;
}

QString lengthUnitId(LengthUnit unit) {
    switch (unit) {
    case LengthUnit::Centimetres: return QStringLiteral("cm");
    case LengthUnit::Millimetres: return QStringLiteral("mm");
    case LengthUnit::Metres: return QStringLiteral("m");
    case LengthUnit::Inches: return QStringLiteral("in");
    }
    return QStringLiteral("cm");
}

LengthUnit lengthUnitFromId(const QString& id) {
    for (const LengthUnit unit : kLengthUnits) {
        if (lengthUnitId(unit) == id) {
            return unit;
        }
    }
    return LengthUnit::Centimetres;
}

QString lengthUnitSuffix(LengthUnit unit) {
    switch (unit) {
    //: The unit after a length's number: centimetres
    case LengthUnit::Centimetres: return QCoreApplication::translate("cumadh::app::LengthUnits", " cm");
    //: The unit after a length's number: millimetres
    case LengthUnit::Millimetres: return QCoreApplication::translate("cumadh::app::LengthUnits", " mm");
    //: The unit after a length's number: metres
    case LengthUnit::Metres: return QCoreApplication::translate("cumadh::app::LengthUnits", " m");
    //: The unit after a length's number: inches
    case LengthUnit::Inches: return QCoreApplication::translate("cumadh::app::LengthUnits", " in");
    }
    return {};
}

QString lengthUnitName(LengthUnit unit) {
    switch (unit) {
    case LengthUnit::Centimetres:
        return QCoreApplication::translate("cumadh::app::LengthUnits", "Centimetres (cm)");
    case LengthUnit::Millimetres:
        return QCoreApplication::translate("cumadh::app::LengthUnits", "Millimetres (mm)");
    case LengthUnit::Metres: return QCoreApplication::translate("cumadh::app::LengthUnits", "Metres (m)");
    case LengthUnit::Inches: return QCoreApplication::translate("cumadh::app::LengthUnits", "Inches (in)");
    }
    return {};
}

LengthUnits& LengthUnits::instance() {
    static LengthUnits units;
    return units;
}

void LengthUnits::setUnit(LengthUnit unit) {
    if (unit == m_unit) {
        return;
    }
    m_unit = unit;
    emit changed(unit);
}

} // namespace cumadh::app
