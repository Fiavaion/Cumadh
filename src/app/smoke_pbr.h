#pragma once

// `cumadh --smoke-pbr [--smoke-output <dir>] [--golden-dir <tests/golden> [--golden-write]]`:
// the lit shading mode in the real application (PRD M4 "PBR lit viewport mode; lights
// (3 point + IBL); image-based lighting from EXR"; MUDBOX_PARITY §9, §10; ADR-018).
//
// A sphere (no UVs) and a plane (UVs over UDIM tiles 1001 and 1002) at the origin, the
// plane hidden at first, in an 800 x 600 viewport with the panels hidden. Steps, each
// checked on a frame read back from the GPU:
//   1. matcap: the frame every later switch back must give again;
//   2. the hotkey (View > Lit Shading, L) under a constant environment of radiance 0.5,
//      lights off, no tone mapping, a diffuse-only material: every sphere pixel shows
//      albedo x 0.5 (sRGB-encoded) whatever its normal: the diffuse irradiance of a
//      constant environment is the constant (render/ibl.h);
//   3. the hotkey again: the matcap frame, pixel for pixel;
//   4. lit again with specular 0.04, gloss 0.5, reflection 1: the sphere's centre shows
//      0.5 x (albedo x 0.96 + 0.04 A + B), A and B the split-sum terms at N.V = 1;
//   5. the environment off and one white key light from the camera: the centre shows
//      albedo x 1, the rim less (Lambert);
//   6. the freeze overlay on the lit sphere (Invert Freeze): striped; cleared: the frame
//      of step 5 again;
//   7. the stencil overlay over the lit sphere: shown, then hidden: step 5's frame again;
//   8. the plane alone with a diffuse texture set chosen through its tile 1001 file
//      (tile.1001.png, tile.1002.png: red and green) under a constant white environment:
//      the left half (u 0..1) is red, the right half (u 1..2) green: each pixel samples
//      its own UDIM tile;
//   9. the golden: the sphere under the default studio environment and lights, tone
//      mapped, with a terracotta material, compared with tests/golden/pbr_sphere.png
//      (golden_image.h, the brush goldens' tolerances), or written with --golden-write;
//  10. the view modes (MUDBOX_PARITY §10, ADR-035; smoke_pbr_view_modes.cpp), on a coarse
//      sphere sunk into a plane, so a crease rings it, each through its View menu command:
//      matcap; Flat, whose sphere row is facets (runs of equal pixels with steps between);
//      the Red Wax matcap (red) and Clay again (the matcap frame, pixel for pixel); Ambient
//      Occlusion on, which darkens the plane at the crease and leaves its open corner and
//      the background as they were; off again (the matcap frame, pixel for pixel); Cavity on
//      (the crease darkens, the background stays) and off (the matcap frame again). With
//      --smoke-output, the starter head in every mode and the Viewport Filters panel in the
//      Light and Dark themes are saved too, and the panel at 1280 x 690 and 640 x 690
//      (every matcap thumbnail whole, the library not scrolling).
// --smoke-output saves every frame. Fails on any Vulkan validation error. Exit code 0
// means pass.

#include "app/smoke_test.h"
#include "core/material/light_rig.h"
#include "core/material/material.h"
#include "render/renderer.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>
#include <utility>
#include <vector>

namespace cumadh::app {

class MainWindow;
struct ReadbackImage;

class PbrSmokeTest final : public QObject {
    Q_OBJECT

  public:
    static constexpr int kGoldenWidth = 200;
    static constexpr int kGoldenHeight = 150;
    static constexpr double kGoldenMeanTolerance = 2.0;
    static constexpr int kGoldenPixelTolerance = 24;
    static constexpr double kGoldenOutlierFraction = 0.01;

    PbrSmokeTest(MainWindow* window, QString outputDirectory, QString goldenDirectory, bool writeGolden);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    enum class Picture { Changes, Any };

    struct Step {
        QString name;
        std::function<void()> act;
        // Empty once the step's work is done and right; "wait" to keep waiting.
        std::function<QString()> check;
        Picture picture = Picture::Changes;
        QString savedAs = QString(); // keep the frame under this name
        QString sameAs = QString();  // the frame must equal this saved one
        std::function<QString(const ReadbackImage&)> inspect = nullptr;
    };

    void buildSteps();
    bool load();
    void onFramePresented();
    void runStep();
    void poll();
    void captureDone();
    void finish(SmokeResult result, const QString& message);
    void key(int keyCode);
    // Lights off or as given, the environment's radiance, tone mapping off.
    void setLighting(float environmentIntensity, bool keyLight);
    void setConstantEnvironment(float radiance);
    void setMaterialOf(std::size_t object, Vec3 diffuse, float specular, float gloss, float reflection);
    QString waitForLighting() const;
    // The sphere's disk on the frame's middle row: centre x and radius in pixels; 0 if none.
    std::pair<int, int> sphereSpan(const ReadbackImage& image) const;
    QString checkGolden(const ReadbackImage& image);
    // smoke_pbr_view_modes.cpp: step 10.
    void addViewModeSteps();
    void addGallerySteps();
    QString checkPanelSizes(); // the gallery's panel pictures at two window sizes
    void trigger(const QString& commandId);
    const std::vector<render::Rgb8>* savedFrame(const QString& name) const;

    MainWindow* m_window;
    QString m_outputDirectory;
    QString m_goldenDirectory;
    bool m_writeGolden = false;
    QTemporaryDir m_tiles;
    std::vector<Step> m_steps;
    std::size_t m_step = 0;
    int m_warmupFrames = 0;
    int m_settleFrames = 0;
    bool m_started = false;
    bool m_captureRequested = false;
    bool m_finished = false;
    std::vector<render::Rgb8> m_previous;
    std::vector<std::pair<QString, std::vector<render::Rgb8>>> m_saved;
    QTimer m_poll;
    QTimer m_watchdog;
    QStringList m_log;
};

} // namespace cumadh::app
