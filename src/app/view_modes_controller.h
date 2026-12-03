#pragma once

// The viewport's view modes (MUDBOX_PARITY §10 "Shading: Matcap (with library), Lit (PBR),
// Flat"; "Viewport filters: Ambient Occlusion (SSAO) ... Cavity (should)"; ADR-035): the
// chosen matcap and the viewport filters, put into the viewport's display options. The
// shading mode itself is the lighting controller's (lighting_controller.h); this controller
// remembers it with the rest.
//
// Persistence (view_settings.h): restoreSaved() reads the saved choices and from then on
// every change is written to preferences.ini. Only normal runs call it (main.cpp), as with the
// layout presets, so a scripted run neither reads nor writes them and every smoke test starts
// from the defaults: clay, matcap shading, filters off.

#include "app/view_settings.h"
#include "render/matcap.h"
#include "render/renderer.h"

#include <QObject>

namespace cumadh::app {

class LightingController;
class VulkanViewport;

class ViewModesController final : public QObject {
    Q_OBJECT

  public:
    ViewModesController(VulkanViewport* viewport, LightingController* lighting, QObject* parent);

    render::MatcapStyle matcap() const { return m_matcap; }
    void setMatcap(render::MatcapStyle style);

    const render::ViewportFilters& filters() const { return m_filters; }
    void setFilters(const render::ViewportFilters& filters);
    void setAmbientOcclusion(bool on);
    void setCavity(bool on);

    // Everything as it would be saved, the lighting's shading mode included.
    ViewSettings settings() const;

    void restoreSaved();

  signals:
    void changed(); // the matcap, a filter, or the shading mode

  private:
    void apply();
    void save() const;

    VulkanViewport* m_viewport;
    LightingController* m_lighting;
    render::MatcapStyle m_matcap = render::MatcapStyle::Clay;
    render::ViewportFilters m_filters;
    bool m_saving = false; // after restoreSaved
};

} // namespace cumadh::app
