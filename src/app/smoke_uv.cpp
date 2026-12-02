#include "app/smoke_uv.h"

#include "app/auto_uv_dialog.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/paint_controller.h"
#include "app/smoke_ui_checks.h"
#include "app/uv_controller.h"
#include "app/uv_layout_dock.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "paint/texture_format.h"
#include "uv/uv_metrics.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QSpinBox>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 300'000;
constexpr double kChangedAtLeast = 0.005; // 0.5 % of pixels differ: "the picture changed"
constexpr double kSameAtMost = 0.001;     // at most 0.1 % differ: "the same picture"

double changedFraction(const std::vector<render::Rgb8>& a, const std::vector<render::Rgb8>& b) {
    if (a.size() != b.size() || a.empty()) {
        return 1.0;
    }
    std::size_t changed = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const int d =
            std::max({std::abs(a[i].r - b[i].r), std::abs(a[i].g - b[i].g), std::abs(a[i].b - b[i].b)});
        changed += d > 4 ? 1 : 0;
    }
    return static_cast<double>(changed) / static_cast<double>(a.size());
}

// A head-like mesh, mirrored in X: a 10 x 10 quad sphere stretched tall, with a nose and a
// narrower jaw (the shape of tests/core/mesh/mirror_test_meshes.h's head proxy), no UVs.
Mesh makeHead() {
    Mesh head = makeQuadSphere(10);
    head.uvs.clear();
    for (Vec3& p : head.positions) {
        p.y *= 1.2f;
        if (p.z > 0.0f) {
            p.z += 0.35f * std::exp(-(8.0f * p.x * p.x + 6.0f * (p.y + 0.05f) * (p.y + 0.05f)));
        }
        if (p.y < -0.3f) {
            p.x *= 0.85f;
        }
    }
    return head;
}

uv::UnwrapOptions firstOptions() {
    uv::UnwrapOptions options;
    options.resolution = 1024;
    options.margin = 4;
    options.tiles = 1;
    options.symmetryAxis = 0;
    return options;
}

bool sameBits(const std::vector<Vec2>& a, const std::vector<Vec2>& b) {
    return a.size() == b.size() &&
           (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec2)) == 0);
}

} // namespace

UvSmokeTest::UvSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(20);
    connect(&m_poll, &QTimer::timeout, this, &UvSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &UvSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
}

void UvSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->viewport()->requestUpdate();
}

bool UvSmokeTest::load() {
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"head", MultiresMesh(makeHead()), true});
    if (scene->objects.front().mesh.addLevel().status != AddLevelStatus::Added) {
        return false;
    }
    QString error;
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->setScene(scene, &error)) {
        m_log << error;
        return false;
    }
    render::DisplayOptions options = viewport->displayOptions();
    options.wireframe = false;
    options.grid = false;
    options.groundPlane = false;
    viewport->setDisplayOptions(options);
    viewport->frameAll();
    // A checker on Diffuse, in lit shading: what new UVs do shows on the surface.
    QImage checker(512, 512, QImage::Format_RGB888);
    for (int y = 0; y < checker.height(); ++y) {
        for (int x = 0; x < checker.width(); ++x) {
            const bool dark = ((x / 32) + (y / 32)) % 2 == 0;
            checker.setPixel(x, y, dark ? qRgb(30, 30, 30) : qRgb(230, 200, 60));
        }
    }
    const QString path = m_scratch.filePath(QStringLiteral("checker.png"));
    if (!checker.save(path) ||
        !m_window->materials()->setChannelTexture(MaterialChannel::Diffuse, path, &error)) {
        m_log << QStringLiteral("checker: %1").arg(error);
        return false;
    }
    m_window->lighting()->setShading(render::ShadingMode::Lit);
    // Open from the start: the panel takes width from the viewport, and frames are compared
    // pixel for pixel across the steps.
    m_window->uvLayoutDock()->show();
    m_window->uvLayoutDock()->raise();
    return true;
}

QString UvSmokeTest::idle() const {
    // The environment is prefiltered on a thread: a frame kept before it arrived differs from
    // every frame after it (CI, Linux, 2026-11-26).
    return m_window->levels()->busy() || m_window->uv()->busy() || m_window->materials()->loading() ||
                   m_window->lighting()->environmentBusy() || m_window->viewport()->scene() == nullptr
               ? QStringLiteral("wait")
               : QString();
}

void UvSmokeTest::buildSteps() {
    LevelController* levels = m_window->levels();
    UvController* uv = m_window->uv();
    const auto mesh = [this]() -> const MultiresMesh& {
        return m_window->viewport()->scene()->objects.front().mesh;
    };
    const auto topCommand = [levels]() -> std::string {
        const UndoStack& history = levels->history();
        return history.index() == 0 ? std::string() : history.command(history.index() - 1).label();
    };
    // The UVs of every level fit their corners and overlap nowhere.
    const auto checkUvs = [mesh]() -> QString {
        for (std::size_t k = 0; k < mesh().levelCount(); ++k) {
            const Mesh& level = mesh().level(k);
            if (level.uvs.size() != level.corners.size()) {
                return QStringLiteral("level %1 has %2 UVs for %3 corners")
                    .arg(k)
                    .arg(level.uvs.size())
                    .arg(level.corners.size());
            }
            const uv::OverlapReport overlaps = uv::findOverlaps(level);
            if (overlaps.overlappingPairs != 0 || overlaps.crossingTiles != 0) {
                return QStringLiteral("level %1: %2 overlapping UV triangle pairs, %3 across tiles")
                    .arg(k)
                    .arg(overlaps.overlappingPairs)
                    .arg(overlaps.crossingTiles);
            }
        }
        return QString();
    };

    m_steps.push_back(
        {QStringLiteral("before"), [] {}, [this] { return idle(); }, Picture::Any, QStringLiteral("before")});
    // The Auto UV dialog (.claude/rules/accessibility.md): every field named and labelled
    // with its own mnemonic, and the options it is given come back out of it.
    m_steps.push_back(
        {QStringLiteral("dialog"), [] {},
         [this, uv] {
             AutoUvDialog dialog(QStringLiteral("head"), firstOptions(), uv->controlsText(), m_window);
             QStringList problems = duplicateMnemonics(&dialog);
             const QList<QLabel*> labels = dialog.findChildren<QLabel*>();
             for (QWidget* field : dialog.findChildren<QWidget*>()) {
                 if (qobject_cast<QAbstractSpinBox*>(field) == nullptr &&
                     qobject_cast<QComboBox*>(field) == nullptr) {
                     continue;
                 }
                 const bool labelled = std::any_of(labels.begin(), labels.end(),
                                                   [field](QLabel* l) { return l->buddy() == field; });
                 if (field->accessibleName().isEmpty() || !labelled) {
                     problems << QStringLiteral("a field without a name or label");
                 }
             }
             const uv::UnwrapOptions back = dialog.options();
             const uv::UnwrapOptions given = firstOptions();
             if (back.resolution != 1024 || back.margin != 4 || back.tiles != 1 ||
                 back.symmetryAxis != std::optional<int>(0) || back.method != given.method ||
                 back.seamsOffFront != given.seamsOffFront || back.densityStrength != given.densityStrength) {
                 problems << QStringLiteral("the dialog changed the options it was given");
             }
             return problems.join(QStringLiteral("; "));
         },
         Picture::Any});
    m_steps.push_back(
        {QStringLiteral("auto-uv"),
         [this, uv] {
             m_historyBefore = m_window->levels()->history().index();
             uv->autoUnwrap(firstOptions());
         },
         [this, levels, topCommand, checkUvs, mesh] {
             if (const QString busy = idle(); !busy.isEmpty()) {
                 return busy;
             }
             if (levels->history().index() != m_historyBefore + 1 || topCommand() != "Auto UV") {
                 return QStringLiteral("'Auto UV' is not on the history");
             }
             if (const QString problem = checkUvs(); !problem.isEmpty()) {
                 return problem;
             }
             UvLayoutDock* dock = m_window->uvLayoutDock();
             if (!dock->isVisible() || !dock->summary().contains(QStringLiteral("1001"))) {
                 return QStringLiteral("the UV Layout panel does not show the layout (%1)")
                     .arg(dock->summary());
             }
             m_unwrapped = mesh().base().uvs;
             const QImage picture = dock->view()->picture();
             save(picture, QStringLiteral("uv_layout.png"));
             const QRgb background = dock->view()->palette().color(QPalette::Base).rgb();
             int drawn = 0;
             for (int y = 0; y < picture.height(); ++y) {
                 for (int x = 0; x < picture.width(); ++x) {
                     drawn += picture.pixel(x, y) != background ? 1 : 0;
                 }
             }
             m_log << QStringLiteral("UV Layout: %1 (%2 pixels drawn)").arg(dock->summary()).arg(drawn);
             if (const std::optional<uv::UnwrapResult>& last = m_window->uv()->lastResult()) {
                 m_log << QStringLiteral("Auto UV: %1 charts, %2 mirrored faces, %3 s")
                              .arg(last->charts)
                              .arg(last->mirroredFaces)
                              .arg(last->seconds, 0, 'f', 2);
             }
             return drawn > picture.width() * picture.height() / 100
                        ? QString()
                        : QStringLiteral("the UV Layout picture is nearly empty");
         },
         Picture::Changes, QStringLiteral("unwrapped")});
    m_steps.push_back({QStringLiteral("undo"), [levels] { levels->undo(); },
                       [this, levels, mesh] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return levels->history().index() == m_historyBefore && mesh().base().uvs.empty() &&
                                          mesh().level(1).uvs.empty()
                                      ? QString()
                                      : QStringLiteral("undo did not take the UVs away again");
                       },
                       Picture::Changes, QString(), QStringLiteral("before")});
    m_steps.push_back({QStringLiteral("redo"), [levels] { levels->redo(); },
                       [this, checkUvs, mesh] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           if (!sameBits(mesh().base().uvs, m_unwrapped)) {
                               return QStringLiteral("redo did not give back the same UVs");
                           }
                           return checkUvs();
                       },
                       Picture::Changes, QString(), QStringLiteral("unwrapped")});
    // Paint on the head: Auto UV asks first. Cancel changes nothing.
    m_steps.push_back(
        {QStringLiteral("paint-cancel"),
         [this, uv] {
             QString error;
             if (!m_window->paint()->setupChannel(1024, paint::defaultFormat(paint::PaintChannel::Diffuse),
                                                  &error)) {
                 m_log << QStringLiteral("set up: %1").arg(error);
             }
             m_historyBefore = m_window->levels()->history().index();
             uv->setConfirmation([this](const QString& question) {
                 m_questions << question;
                 return false;
             });
             uv::UnwrapOptions options = firstOptions();
             options.symmetryAxis.reset();
             uv->autoUnwrap(options);
         },
         [this, mesh] {
             if (const QString busy = idle(); !busy.isEmpty()) {
                 return busy;
             }
             if (m_questions.size() != 1 || !m_questions.front().contains(QStringLiteral("paint"))) {
                 return QStringLiteral("Auto UV did not ask before replacing UVs under paint (%1)")
                     .arg(m_log.join(QStringLiteral(", ")));
             }
             return m_window->levels()->history().index() == m_historyBefore &&
                            sameBits(mesh().base().uvs, m_unwrapped)
                        ? QString()
                        : QStringLiteral("cancelling the question still changed the UVs");
         },
         Picture::Any});
    // Answered Unwrap: two tiles this time, with xatlas's charts (few seams gives the head
    // one chart, which one tile holds); the paint stays as it was.
    m_steps.push_back(
        {QStringLiteral("paint-unwrap"),
         [this, uv] {
             uv->setConfirmation([this](const QString& question) {
                 m_questions << question;
                 return true;
             });
             uv::UnwrapOptions options = firstOptions();
             options.symmetryAxis.reset();
             options.tiles = 2;
             options.method = uv::UnwrapMethod::Charts;
             uv->autoUnwrap(options);
         },
         [this, topCommand, checkUvs, mesh] {
             if (const QString busy = idle(); !busy.isEmpty()) {
                 return busy;
             }
             if (m_window->levels()->history().index() != m_historyBefore + 1 || topCommand() != "Auto UV") {
                 return QStringLiteral("the second Auto UV is not on the history");
             }
             if (sameBits(mesh().base().uvs, m_unwrapped)) {
                 return QStringLiteral("the second Auto UV did not replace the UVs");
             }
             const paint::PaintDocument* document = m_window->paint()->document(0);
             if (document == nullptr || document->channels().size() != 1) {
                 return QStringLiteral("the paint did not stay as it was");
             }
             const std::optional<uv::UnwrapResult>& last = m_window->uv()->lastResult();
             if (!last || last->tilesUsed != 2) {
                 return QStringLiteral("the second Auto UV did not use two tiles");
             }
             save(m_window->uvLayoutDock()->view()->picture(), QStringLiteral("uv_layout_two_tiles.png"));
             return checkUvs();
         },
         Picture::Any, QStringLiteral("two-tiles")});
}

void UvSmokeTest::onFramePresented() {
    if (m_finished) {
        return;
    }
    if (!m_started) {
        if (++m_warmupFrames < kWarmupFrames) {
            m_window->viewport()->requestUpdate();
            return;
        }
        m_started = true;
        if (!load()) {
            finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, the head could not be shown: %1")
                                                   .arg(m_log.join(QStringLiteral(", "))));
            return;
        }
        QTimer::singleShot(0, this, &UvSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && m_window->viewport()->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &UvSmokeTest::captureDone);
    }
}

void UvSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void UvSmokeTest::poll() {
    const QString result = m_steps[m_step].check();
    if (result == QStringLiteral("wait")) {
        return;
    }
    m_poll.stop();
    if (!result.isEmpty()) {
        finish(SmokeResult::BrokenPromise,
               QStringLiteral("FAIL, step '%1': %2").arg(m_steps[m_step].name, result));
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    viewport->requestReadback();
    m_captureRequested = true;
    viewport->requestUpdate();
}

void UvSmokeTest::save(const QImage& image, const QString& name) const {
    if (m_outputDirectory.isEmpty()) {
        return;
    }
    const QString path = QDir(m_outputDirectory).filePath(name);
    if (!image.save(path)) {
        spdlog::warn("Could not save {}", path.toStdString());
    }
}

void UvSmokeTest::captureDone() {
    const Step& step = m_steps[m_step];
    const ReadbackImage image = m_window->viewport()->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }
    const double changed = changedFraction(image.pixels, m_previous);
    m_log << QStringLiteral("%1 %2%").arg(step.name).arg(changed * 100.0, 0, 'f', 1);
    if (step.picture == Picture::Changes && changed < kChangedAtLeast) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': the picture did not change (%2 %)")
                                             .arg(step.name)
                                             .arg(changed * 100.0, 0, 'f', 2));
        return;
    }
    if (!step.sameAs.isEmpty()) {
        const auto saved = std::find_if(m_saved.begin(), m_saved.end(),
                                        [&step](const auto& entry) { return entry.first == step.sameAs; });
        const double differs = saved == m_saved.end() ? 1.0 : changedFraction(image.pixels, saved->second);
        if (differs > kSameAtMost) {
            finish(SmokeResult::WrongColour,
                   QStringLiteral("FAIL, step '%1': %2 % differs from the frame '%3'")
                       .arg(step.name)
                       .arg(differs * 100.0, 0, 'f', 2)
                       .arg(step.sameAs));
            return;
        }
    }
    if (!step.savedAs.isEmpty()) {
        m_saved.emplace_back(step.savedAs, image.pixels);
        QImage png(image.width, image.height, QImage::Format_RGB888);
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const render::Rgb8 c = image.at(x, y);
                png.setPixel(x, y, qRgb(c.r, c.g, c.b));
            }
        }
        save(png, QStringLiteral("uv_%1_%2.png").arg(m_step, 2, 10, QLatin1Char('0')).arg(step.savedAs));
    }
    if (validationErrorCount() > 0) {
        finish(SmokeResult::ValidationErrors,
               QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                   .arg(validationErrorCount()));
        return;
    }
    m_previous = image.pixels;
    if (++m_step < m_steps.size()) {
        runStep();
        return;
    }
    finish(SmokeResult::Pass, QStringLiteral("PASS, %1 Auto UV steps: %2")
                                  .arg(m_steps.size())
                                  .arg(m_log.join(QStringLiteral(", "))));
}

void UvSmokeTest::finish(SmokeResult result, const QString& message) {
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
