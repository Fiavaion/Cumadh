#pragma once

// The viewport's shading mode and lights (MUDBOX_PARITY §10 "Shading: Matcap ..., Lit
// (PBR)", "Lighting: 3-point default, IBL from EXR, light presets panel", "Tone Mapping";
// PRD M4; ADR-018).
//
// Holds the light rig (core/material/light_rig.h) and puts it, with the shading mode, into
// the viewport's display options. Environments are read with io/image and prefiltered
// (render/ibl.h) on a worker thread, a fraction of a second per image on all cores, so
// the interface never waits for them; the maps go to the viewport when they are ready.
// The default studio environment (assets/environments/studio.exr, made by
// tools/gen_environment.py) is prepared once at start. One environment is prepared at a
// time: a request made meanwhile waits for it and then runs, and only the latest request
// is kept. The worker is joined when the controller is destroyed.

#include "core/material/light_rig.h"
#include "render/ibl.h"
#include "render/renderer.h"

#include <QObject>
#include <QString>

#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace cumadh::app {

class VulkanViewport;

class LightingController final : public QObject {
    Q_OBJECT

  public:
    LightingController(VulkanViewport* viewport, QObject* parent);
    ~LightingController() override;

    const LightRig& rig() const { return m_rig; }
    // Applies `rig` (lights, exposure, tone mapping at once; a new environment file is
    // prepared and shown when ready).
    void setRig(const LightRig& rig);

    render::ShadingMode shading() const { return m_shading; }
    void setShading(render::ShadingMode mode);

    // Shows `path`'s image (EXR, HDR TIFF, PNG ...) as the environment; empty: the default
    // studio. Errors arrive through message().
    void setEnvironmentFile(const QString& path);
    // Shows an environment made in memory (tests): prepared as a file would be.
    void setEnvironmentImage(std::shared_ptr<const render::EquirectImage> image, const QString& label);
    // True while an environment is being prepared.
    bool environmentBusy() const;
    // What the environment shown is: the file's name, "Default studio", or the label.
    QString environmentName() const { return m_environmentName; }

    // Light presets (MUDBOX_PARITY §1 "Lighting Presets"): the rig as a JSON file.
    bool saveRig(const QString& path, QString* error) const;
    bool loadRig(const QString& path, QString* error);

    static QString defaultEnvironmentPath();

  signals:
    void changed();            // rig or shading mode
    void environmentChanged(); // new maps in the viewport, or the preparation failed
    void message(const QString& text);

  private:
    struct Request {
        QString path; // empty with an image: the image
        std::shared_ptr<const render::EquirectImage> image;
        QString label;
    };
    void apply();
    void request(Request request);
    void startWorker(Request request);
    void finished(std::shared_ptr<const render::EnvironmentMaps> maps, const QString& name,
                  const QString& error);

    VulkanViewport* m_viewport;
    LightRig m_rig = defaultLightRig();
    render::ShadingMode m_shading = render::ShadingMode::Matcap;
    QString m_environmentName;
    std::thread m_worker;
    bool m_busy = false;
    std::optional<Request> m_pending;
};

} // namespace cumadh::app
