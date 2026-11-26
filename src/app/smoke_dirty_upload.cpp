#include "app/smoke_dirty_upload.h"

#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"
#include "core/scene/scene.h"
#include "core/undo/stroke_delta.h"

#include <QCoreApplication>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 240'000;
constexpr std::size_t kLevel = 3;
constexpr float kDabRadius = 0.3f;        // on the unit quad sphere
constexpr double kChangedAtLeast = 0.002; // of the pixels: "the dab shows"
// A posted patch asks for a frame, and the frame after it is posted records it; a frame
// already on its way when the dab ran may still be reported first. Counted in presented
// frames, not time: a software renderer (lavapipe) takes longer than one poll per frame,
// and the poll's own job then ran before the frame that records the patch (TD-062). Only
// the patch's own frame request drives frames meanwhile, so a patch shown only after some
// unrelated event still fails, by kPatchWait if no frame comes at all.
constexpr int kFramesForPatch = 3;
constexpr std::chrono::seconds kPatchWait{10};

// How many pixels differ at all, as a fraction.
double differingFraction(const std::vector<render::Rgb8>& a, const std::vector<render::Rgb8>& b) {
    if (a.size() != b.size() || a.empty()) {
        return 1.0;
    }
    std::size_t differing = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        differing += a[i] == b[i] ? 0 : 1;
    }
    return static_cast<double>(differing) / static_cast<double>(a.size());
}

} // namespace

DirtyUploadSmokeTest::DirtyUploadSmokeTest(MainWindow* window) : m_window(window) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(50);
    connect(&m_poll, &QTimer::timeout, this, &DirtyUploadSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this,
            &DirtyUploadSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    buildSteps();
}

void DirtyUploadSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->viewport()->requestUpdate();
}

// A dab at the surface under a point near the view's centre: the vertices within
// kDabRadius rise by `height` along their normals, with a smooth falloff. Found and
// marked as the stroke worker does: raycast, gather, setPositions, dirty leaves; and,
// like every mesh edit (CLAUDE.md), recorded on the undo history.
QString DirtyUploadSmokeTest::dab(float height) {
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->finishRenderJobs()) {
        return QStringLiteral("the render thread did not answer");
    }
    MultiresMesh& mesh = viewport->sharedScene()->objects.front().mesh;
    const std::size_t level = mesh.activeLevel();
    const QSize size = viewport->size();
    const Vec2 pixels{static_cast<float>(size.width()), static_cast<float>(size.height())};
    const Ray ray = rayThroughPixel(viewport->camera(), Vec2{pixels.x * 0.55f, pixels.y * 0.45f}, pixels);
    const std::optional<RayHit> hit = mesh.raycast(ray);
    if (!hit) {
        return QStringLiteral("the ray through the view missed the mesh");
    }
    std::vector<GatherHit> gathered;
    mesh.gather(hit->point, kDabRadius, gathered);
    std::vector<uint32_t> vertices;
    std::vector<Vec3> positions;
    const std::vector<TangentFrame>& frames = mesh.levelData(level).frames;
    for (const GatherHit& g : gathered) {
        const float s = g.distance / kDabRadius;
        vertices.push_back(g.vertex);
        positions.push_back(mesh.level(level).positions[g.vertex] +
                            frames[g.vertex].normal * (height * (1 - s * s) * (1 - s * s)));
    }
    StrokeRecorder recorder(mesh);
    if (vertices.size() < 10 || !recorder.beginStroke(level)) {
        return QStringLiteral("the dab moved nothing");
    }
    recorder.recordBefore(vertices);
    if (!mesh.setPositions(level, vertices, positions)) {
        return QStringLiteral("the dab moved nothing");
    }
    std::unique_ptr<StrokeDelta> delta = recorder.endStroke("sculpt");
    if (delta == nullptr) {
        return QStringLiteral("the dab was not recorded for undo");
    }
    m_window->levels()->recordStroke(std::move(delta));
    const std::vector<uint32_t> leaves = mesh.levelBvh(level)->takeDirtyLeaves();
    const VertexPatch patch = makeVertexPatch(mesh.level(level), *mesh.levelBvh(level), leaves);
    const double share = static_cast<double>(patch.positions.size()) / mesh.level(level).vertexCount();
    m_log << QStringLiteral("dab: %1 vertices, %2 of %3 leaves dirty, patch %4 % of the level")
                 .arg(vertices.size())
                 .arg(leaves.size())
                 .arg(mesh.levelBvh(level)->leaves().size())
                 .arg(share * 100.0, 0, 'f', 1);
    if (share >= 0.5) {
        return QStringLiteral("the patch covered %1 % of the level, not a part of it").arg(share * 100.0);
    }
    viewport->markDirty(0, level, leaves);
    return {};
}

void DirtyUploadSmokeTest::buildSteps() {
    VulkanViewport* viewport = m_window->viewport();
    LevelController* levels = m_window->levels();
    const auto options = [viewport](bool wireframe) {
        render::DisplayOptions display = viewport->displayOptions();
        display.wireframe = wireframe;
        display.grid = false;
        display.groundPlane = false;
        viewport->setDisplayOptions(display);
    };
    auto levelError = std::make_shared<QString>();
    auto uploaded = std::make_shared<bool>(false);
    const auto uploadAgain = [viewport, levelError, uploaded] {
        *uploaded = false;
        viewport->showLevel(0, kLevel, [levelError, uploaded](const QString& error) {
            *levelError = error;
            *uploaded = true;
        });
    };
    const auto whenUploaded = [levelError, uploaded] {
        if (!*uploaded) {
            return QStringLiteral("wait");
        }
        return levelError->isEmpty() ? QString() : QStringLiteral("full upload: %1").arg(*levelError);
    };
    auto dabError = std::make_shared<QString>();

    m_steps.push_back({QStringLiteral("levels"), [options] { options(false); },
                       [this, levels] {
                           if (levels->busy()) {
                               return QStringLiteral("wait");
                           }
                           const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
                           if (mesh.highestLevel() < kLevel) {
                               levels->addLevel();
                               return QStringLiteral("wait");
                           }
                           return mesh.activeLevel() == kLevel ? QString() : QStringLiteral("wait");
                       }});
    for (const bool wireframe : {false, true}) {
        const QString suffix = wireframe ? QStringLiteral("-wireframe") : QString();
        m_steps.push_back({QStringLiteral("before") + suffix, [options, wireframe] { options(wireframe); },
                           [] { return QString(); }});
        m_steps.push_back(
            {QStringLiteral("partial") + suffix,
             [this, dabError, wireframe] {
                 *dabError = dab(wireframe ? -0.06f : 0.08f);
                 m_framesAtDab = m_framesSeen;
                 m_dabAt = std::chrono::steady_clock::now();
             },
             [this, dabError] {
                 if (!dabError->isEmpty()) {
                     return *dabError;
                 }
                 if (!m_window->viewport()->takePatchUploadTimes().empty()) {
                     return QString();
                 }
                 if (m_framesSeen - m_framesAtDab > kFramesForPatch) {
                     return QStringLiteral("the render thread applied no patch within %1 frames")
                         .arg(kFramesForPatch);
                 }
                 if (std::chrono::steady_clock::now() - m_dabAt > kPatchWait) {
                     return QStringLiteral("the render thread drew no frame for the patch in %1 s")
                         .arg(kPatchWait.count());
                 }
                 return QStringLiteral("wait");
             }});
        m_steps.push_back({QStringLiteral("full") + suffix, uploadAgain, whenUploaded});
    }
}

void DirtyUploadSmokeTest::onFramePresented() {
    if (m_finished) {
        return;
    }
    ++m_framesSeen;
    if (!m_started) {
        if (++m_warmupFrames < kWarmupFrames || m_window->viewport()->scene() == nullptr) {
            m_window->viewport()->requestUpdate();
            return;
        }
        m_started = true;
        QTimer::singleShot(0, this, &DirtyUploadSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && m_window->viewport()->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &DirtyUploadSmokeTest::captureDone);
    }
}

void DirtyUploadSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void DirtyUploadSmokeTest::poll() {
    const QString result = m_steps[m_step].check();
    if (result == QStringLiteral("wait")) {
        return;
    }
    m_poll.stop();
    if (!result.isEmpty()) {
        finish(SmokeResult::WrongColour,
               QStringLiteral("FAIL, step '%1': %2").arg(m_steps[m_step].name, result));
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    viewport->requestReadback();
    m_captureRequested = true;
    viewport->requestUpdate();
}

QString DirtyUploadSmokeTest::compare(const QString& partial, const QString& full, const QString& before) {
    const auto frame = [this](const QString& name) -> const std::vector<render::Rgb8>* {
        for (const auto& [saved, pixels] : m_frames) {
            if (saved == name) {
                return &pixels;
            }
        }
        return nullptr;
    };
    const std::vector<render::Rgb8>* p = frame(partial);
    const std::vector<render::Rgb8>* f = frame(full);
    const std::vector<render::Rgb8>* b = frame(before);
    if (p == nullptr || f == nullptr || b == nullptr) {
        return QStringLiteral("a frame is missing");
    }
    const double patchedVsFull = differingFraction(*p, *f);
    const double patchedVsBefore = differingFraction(*p, *b);
    m_log << QStringLiteral("%1: %2 % of pixels differ from the full upload, %3 % from before the dab")
                 .arg(partial)
                 .arg(patchedVsFull * 100.0, 0, 'f', 4)
                 .arg(patchedVsBefore * 100.0, 0, 'f', 2);
    if (patchedVsFull > 0.0) {
        return QStringLiteral("the patched frame differs from the fully uploaded one in %1 % of pixels")
            .arg(patchedVsFull * 100.0, 0, 'f', 4);
    }
    if (patchedVsBefore < kChangedAtLeast) {
        return QStringLiteral("the dab does not show (%1 % of pixels changed)").arg(patchedVsBefore * 100.0);
    }
    return {};
}

void DirtyUploadSmokeTest::captureDone() {
    const Step& step = m_steps[m_step];
    ReadbackImage image = m_window->viewport()->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }
    m_frames.emplace_back(step.name, std::move(image.pixels));
    if (step.name.startsWith(QStringLiteral("full"))) {
        const QString suffix = step.name.mid(4);
        const QString failure =
            compare(QStringLiteral("partial") + suffix, step.name, QStringLiteral("before") + suffix);
        if (!failure.isEmpty()) {
            finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': %2").arg(step.name, failure));
            return;
        }
    }
    if (validationErrorCount() > 0) {
        finish(SmokeResult::ValidationErrors,
               QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                   .arg(validationErrorCount()));
        return;
    }
    if (++m_step < m_steps.size()) {
        runStep();
        return;
    }
    finish(SmokeResult::Pass, QStringLiteral("PASS, %1").arg(m_log.join(QStringLiteral("; "))));
}

void DirtyUploadSmokeTest::finish(SmokeResult result, const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_poll.stop();
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
