// The remembered view modes (view_settings.h; MUDBOX_PARITY §10, ADR-035): what is saved comes
// back, and a missing, damaged or out-of-range value gives the default or the nearest limit.
// Written to a temporary file, never the user's preferences.

#include "app/view_settings.h"

#include <QSettings>
#include <QTemporaryDir>

#include <catch2/catch_test_macros.hpp>

using cumadh::app::loadViewSettings;
using cumadh::app::saveViewSettings;
using cumadh::app::ViewSettings;

namespace {

QString iniIn(const QTemporaryDir& dir) { return dir.filePath(QStringLiteral("preferences.ini")); }

} // namespace

TEST_CASE("View settings: nothing saved gives the defaults", "[app][view]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QSettings settings(iniIn(dir), QSettings::IniFormat);
    const ViewSettings view = loadViewSettings(settings);
    CHECK(view == ViewSettings{});
    CHECK(view.shading == ViewSettings::Shading::Matcap);
    CHECK(view.matcap == QStringLiteral("clay"));
    CHECK_FALSE(view.ambientOcclusion);
    CHECK_FALSE(view.cavity);
}

TEST_CASE("View settings: a saved choice comes back", "[app][view]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    for (const ViewSettings::Shading shading :
         {ViewSettings::Shading::Matcap, ViewSettings::Shading::Lit, ViewSettings::Shading::Flat}) {
        ViewSettings saved;
        saved.shading = shading;
        saved.matcap = QStringLiteral("redWax");
        saved.ambientOcclusion = true;
        saved.aoStrengthPercent = 70;
        saved.aoRadiusPercent = 12;
        saved.cavity = true;
        saved.cavityStrengthPercent = 35;
        {
            QSettings settings(iniIn(dir), QSettings::IniFormat);
            saveViewSettings(settings, saved);
        } // written to the file when it goes
        const QSettings settings(iniIn(dir), QSettings::IniFormat);
        CHECK(loadViewSettings(settings) == saved);
    }
}

TEST_CASE("View settings: bad values give defaults or limits", "[app][view]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    {
        QSettings settings(iniIn(dir), QSettings::IniFormat);
        settings.setValue(QStringLiteral("view/shading"), QStringLiteral("wireframe-ish"));
        settings.setValue(QStringLiteral("view/aoStrengthPercent"), 500);
        settings.setValue(QStringLiteral("view/aoRadiusPercent"), -3);
        settings.setValue(QStringLiteral("view/cavityStrengthPercent"), QStringLiteral("lots"));
    }
    const QSettings settings(iniIn(dir), QSettings::IniFormat);
    const ViewSettings view = loadViewSettings(settings);
    CHECK(view.shading == ViewSettings::Shading::Matcap);
    CHECK(view.aoStrengthPercent == ViewSettings::kMaxStrengthPercent);
    CHECK(view.aoRadiusPercent == ViewSettings::kMinRadiusPercent);
    CHECK(view.cavityStrengthPercent == ViewSettings{}.cavityStrengthPercent);
}
