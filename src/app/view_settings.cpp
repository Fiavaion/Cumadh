#include "app/view_settings.h"

#include <QSettings>

#include <algorithm>

namespace cumadh::app {
namespace {

const QString kShading = QStringLiteral("view/shading");
const QString kMatcap = QStringLiteral("view/matcap");
const QString kAmbientOcclusion = QStringLiteral("view/ambientOcclusion");
const QString kAoStrength = QStringLiteral("view/aoStrengthPercent");
const QString kAoRadius = QStringLiteral("view/aoRadiusPercent");
const QString kCavity = QStringLiteral("view/cavity");
const QString kCavityStrength = QStringLiteral("view/cavityStrengthPercent");

int readInt(const QSettings& settings, const QString& key, int fallback, int minimum, int maximum) {
    bool ok = false;
    const int value = settings.value(key).toInt(&ok);
    return ok ? std::clamp(value, minimum, maximum) : fallback;
}

QString shadingName(ViewSettings::Shading shading) {
    switch (shading) {
    case ViewSettings::Shading::Lit: return QStringLiteral("lit");
    case ViewSettings::Shading::Flat: return QStringLiteral("flat");
    case ViewSettings::Shading::Matcap: break;
    }
    return QStringLiteral("matcap");
}

} // namespace

ViewSettings loadViewSettings(const QSettings& settings) {
    const ViewSettings defaults;
    ViewSettings view;
    const QString shading = settings.value(kShading).toString();
    view.shading = shading == QLatin1String("lit")    ? ViewSettings::Shading::Lit
                   : shading == QLatin1String("flat") ? ViewSettings::Shading::Flat
                                                      : ViewSettings::Shading::Matcap;
    const QString matcap = settings.value(kMatcap).toString();
    view.matcap = matcap.isEmpty() ? defaults.matcap : matcap; // an unknown id is the controller's to refuse
    view.ambientOcclusion = settings.value(kAmbientOcclusion, defaults.ambientOcclusion).toBool();
    view.aoStrengthPercent =
        readInt(settings, kAoStrength, defaults.aoStrengthPercent, 0, ViewSettings::kMaxStrengthPercent);
    view.aoRadiusPercent = readInt(settings, kAoRadius, defaults.aoRadiusPercent,
                                   ViewSettings::kMinRadiusPercent, ViewSettings::kMaxRadiusPercent);
    view.cavity = settings.value(kCavity, defaults.cavity).toBool();
    view.cavityStrengthPercent = readInt(settings, kCavityStrength, defaults.cavityStrengthPercent, 0,
                                         ViewSettings::kMaxStrengthPercent);
    return view;
}

void saveViewSettings(QSettings& settings, const ViewSettings& view) {
    settings.setValue(kShading, shadingName(view.shading));
    settings.setValue(kMatcap, view.matcap);
    settings.setValue(kAmbientOcclusion, view.ambientOcclusion);
    settings.setValue(kAoStrength, view.aoStrengthPercent);
    settings.setValue(kAoRadius, view.aoRadiusPercent);
    settings.setValue(kCavity, view.cavity);
    settings.setValue(kCavityStrength, view.cavityStrengthPercent);
}

} // namespace cumadh::app
