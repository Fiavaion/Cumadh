#pragma once

// The viewport's view modes as remembered between launches (MUDBOX_PARITY §10 "Shading:
// Matcap (with library), Lit (PBR), Flat"; "Viewport filters: Ambient Occlusion (SSAO) ...
// Cavity"; ADR-035): the shading mode, the matcap and the filters' settings, in the
// preferences file of small remembered choices (app_settings.h). Read and written by
// ViewModesController in normal runs only, so scripted runs always start from the defaults.
//
// Plain values with no renderer types, so cumadh_app_tests can check the round trip without
// a GPU. A missing or unreadable key gives its default; numbers are clamped to their ranges.

#include <QString>

class QSettings;

namespace cumadh::app {

struct ViewSettings {
    enum class Shading { Matcap, Lit, Flat };

    static constexpr int kMaxStrengthPercent = 100;
    static constexpr int kMinRadiusPercent = 1; // of the scene's bounding radius
    static constexpr int kMaxRadiusPercent = 50;

    Shading shading = Shading::Matcap;
    QString matcap = QStringLiteral("clay"); // render::matcapId()
    bool ambientOcclusion = false;
    int aoStrengthPercent = 100;
    int aoRadiusPercent = 10;
    bool cavity = false;
    int cavityStrengthPercent = 50;

    friend bool operator==(const ViewSettings&, const ViewSettings&) = default;
};

ViewSettings loadViewSettings(const QSettings& settings);
void saveViewSettings(QSettings& settings, const ViewSettings& view);

} // namespace cumadh::app
