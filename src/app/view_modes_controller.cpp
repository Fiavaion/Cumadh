#include "app/view_modes_controller.h"

#include "app/app_settings.h"
#include "app/lighting_controller.h"
#include "app/viewport/vulkan_viewport.h"

#include <cmath>

namespace cumadh::app {
namespace {

render::ShadingMode shadingOf(ViewSettings::Shading shading) {
    switch (shading) {
    case ViewSettings::Shading::Lit: return render::ShadingMode::Lit;
    case ViewSettings::Shading::Flat: return render::ShadingMode::Flat;
    case ViewSettings::Shading::Matcap: break;
    }
    return render::ShadingMode::Matcap;
}

ViewSettings::Shading settingOf(render::ShadingMode shading) {
    switch (shading) {
    case render::ShadingMode::Lit: return ViewSettings::Shading::Lit;
    case render::ShadingMode::Flat: return ViewSettings::Shading::Flat;
    case render::ShadingMode::Matcap: break;
    }
    return ViewSettings::Shading::Matcap;
}

int percent(float fraction) { return static_cast<int>(std::lround(fraction * 100.0f)); }

} // namespace

ViewModesController::ViewModesController(VulkanViewport* viewport, LightingController* lighting,
                                         QObject* parent)
    : QObject(parent), m_viewport(viewport), m_lighting(lighting) {
    apply();
    connect(m_lighting, &LightingController::changed, this, [this] {
        save(); // the shading mode may have changed
        emit changed();
    });
}

void ViewModesController::setMatcap(render::MatcapStyle style) {
    if (style == m_matcap) {
        return;
    }
    m_matcap = style;
    apply();
    save();
    emit changed();
}

void ViewModesController::setFilters(const render::ViewportFilters& filters) {
    if (filters == m_filters) {
        return;
    }
    m_filters = filters;
    apply();
    save();
    emit changed();
}

void ViewModesController::setAmbientOcclusion(bool on) {
    render::ViewportFilters filters = m_filters;
    filters.ambientOcclusion = on;
    setFilters(filters);
}

void ViewModesController::setCavity(bool on) {
    render::ViewportFilters filters = m_filters;
    filters.cavity = on;
    setFilters(filters);
}

ViewSettings ViewModesController::settings() const {
    ViewSettings view;
    view.shading = settingOf(m_lighting->shading());
    view.matcap = QString::fromLatin1(render::matcapId(m_matcap));
    view.ambientOcclusion = m_filters.ambientOcclusion;
    view.aoStrengthPercent = percent(m_filters.aoStrength);
    view.aoRadiusPercent = percent(m_filters.aoRadius);
    view.cavity = m_filters.cavity;
    view.cavityStrengthPercent = percent(m_filters.cavityStrength);
    return view;
}

void ViewModesController::restoreSaved() {
    const ViewSettings view = loadViewSettings(appSettings());
    m_matcap = render::matcapFromId(view.matcap.toStdString());
    m_filters.ambientOcclusion = view.ambientOcclusion;
    m_filters.aoStrength = static_cast<float>(view.aoStrengthPercent) / 100.0f;
    m_filters.aoRadius = static_cast<float>(view.aoRadiusPercent) / 100.0f;
    m_filters.cavity = view.cavity;
    m_filters.cavityStrength = static_cast<float>(view.cavityStrengthPercent) / 100.0f;
    apply();
    m_lighting->setShading(shadingOf(view.shading)); // emits changed when it differs
    m_saving = true;
    emit changed();
}

void ViewModesController::apply() {
    render::DisplayOptions options = m_viewport->displayOptions(); // the rest stays
    options.matcap = m_matcap;
    options.filters = m_filters;
    m_viewport->setDisplayOptions(options);
}

void ViewModesController::save() const {
    if (!m_saving) {
        return;
    }
    QSettings settings = appSettings();
    saveViewSettings(settings, this->settings());
}

} // namespace cumadh::app
