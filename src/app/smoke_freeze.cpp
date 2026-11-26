#include "app/smoke_freeze.h"

#include "app/freeze_controller.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"

#include <QCoreApplication>
#include <QDir>
#include <QImage>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 180'000;
constexpr double kChangedAtLeast = 0.005; // 0.5 % of pixels differ: "the picture changed"
constexpr double kSameAtMost = 0.001;     // at most 0.1 % differ: "the same picture"
constexpr std::size_t kLevel = 3;
constexpr double kCurvature = 3.0;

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

int brightness(render::Rgb8 c) { return (299 * c.r + 587 * c.g + 114 * c.b) / 1000; }

bool isBackground(render::Rgb8 c) { return c == render::kBackgroundColor; }

} // namespace

FreezeSmokeTest::FreezeSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(20);
    connect(&m_poll, &QTimer::timeout, this, &FreezeSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &FreezeSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
}

void FreezeSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->viewport()->requestUpdate();
}

// A 96-quad sphere with three levels (6 144 quads at level 3), shown at level 3.
bool FreezeSmokeTest::load() {
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"sphere", makeQuadSphere(4), true});
    MultiresMesh& mesh = scene->objects.front().mesh;
    for (std::size_t k = 0; k < kLevel; ++k) {
        if (mesh.addLevel().status != AddLevelStatus::Added) {
            return false;
        }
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
    m_startPositions = mesh.active().positions;
    return true;
}

QString FreezeSmokeTest::idle() const {
    return m_window->levels()->busy() || m_window->lighting()->environmentBusy() ||
                   m_window->viewport()->scene() == nullptr
               ? QStringLiteral("wait")
               : QString();
}

double FreezeSmokeTest::stripedFraction(const ReadbackImage& image) const {
    const int half = std::max(
        1, static_cast<int>(std::lround(m_window->viewport()->displayOptions().freezeStripePixels / 2.0f)));
    std::size_t sphere = 0;
    std::size_t striped = 0;
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x + half < image.width; ++x) {
            const render::Rgb8 a = image.at(x, y);
            const render::Rgb8 b = image.at(x + half, y);
            if (isBackground(a) || isBackground(b)) {
                continue;
            }
            ++sphere;
            striped += std::abs(brightness(a) - brightness(b)) > 20 ? 1 : 0;
        }
    }
    return sphere == 0 ? 0.0 : static_cast<double>(striped) / static_cast<double>(sphere);
}

void FreezeSmokeTest::buildSteps() {
    LevelController* levels = m_window->levels();
    FreezeController* freeze = m_window->freeze();
    const auto mesh = [this]() -> const MultiresMesh& {
        return m_window->viewport()->scene()->objects.front().mesh;
    };
    const auto topCommand = [levels]() -> std::string {
        const UndoStack& history = levels->history();
        return history.index() == 0 ? std::string() : history.command(history.index() - 1).label();
    };
    // How many vertices of the shown level have a mask of exactly 1 and how many are not 0.
    const auto frozenCount = [mesh](bool exactlyOne) {
        const Mesh& level = mesh().active();
        std::size_t count = 0;
        for (uint32_t v = 0; v < level.positions.size(); ++v) {
            const float f = freezeAt(level, v);
            count += (exactlyOne ? f == 1.0f : f != 0.0f) ? 1 : 0;
        }
        return count;
    };
    const auto commandDone = [this, topCommand](const char* label) {
        return [this, topCommand, label] {
            if (const QString busy = idle(); !busy.isEmpty()) {
                return busy;
            }
            return topCommand() == label
                       ? QString()
                       : QStringLiteral("'%1' is not on the history").arg(QLatin1String(label));
        };
    };

    m_steps.push_back({QStringLiteral("plain"), [] {}, [this] { return idle(); }, Picture::Any,
                       QStringLiteral("plain"), QString(),
                       [this](const ReadbackImage& image) {
                           m_plainStripes = stripedFraction(image);
                           return QString();
                       }});
    m_steps.push_back(
        {QStringLiteral("invert"), [freeze] { freeze->invert(); },
         [commandDone, frozenCount, mesh] {
             if (const QString done = commandDone("Invert freeze")(); !done.isEmpty()) {
                 return done;
             }
             return frozenCount(true) == mesh().active().positions.size()
                        ? QString()
                        : QStringLiteral("Invert Freeze did not freeze the whole level");
         },
         Picture::Changes, QStringLiteral("all-frozen"), QString(),
         [this](const ReadbackImage& image) {
             const double stripes = stripedFraction(image);
             m_log << QStringLiteral("stripes %1 % frozen, %2 % plain")
                          .arg(stripes * 100.0, 0, 'f', 1)
                          .arg(m_plainStripes * 100.0, 0, 'f', 1);
             return stripes > 0.2 && stripes > 4.0 * m_plainStripes
                        ? QString()
                        : QStringLiteral("the frozen sphere shows no stripes (%1 %)").arg(stripes * 100.0);
         }});
    m_steps.push_back({QStringLiteral("hide-overlay"), [freeze] { freeze->setShowFreeze(false); },
                       [this] { return idle(); }, Picture::Changes, QString(), QStringLiteral("plain")});
    m_steps.push_back({QStringLiteral("show-overlay"), [freeze] { freeze->setShowFreeze(true); },
                       [this] { return idle(); }, Picture::Changes, QString(), QStringLiteral("all-frozen")});
    m_steps.push_back({QStringLiteral("opacity-0"), [freeze] { freeze->setOverlayOpacityPercent(0); },
                       [this] { return idle(); }, Picture::Changes, QString(), QStringLiteral("plain")});
    m_steps.push_back({QStringLiteral("opacity-60"), [freeze] { freeze->setOverlayOpacityPercent(60); },
                       [this] { return idle(); }, Picture::Changes, QString(), QStringLiteral("all-frozen")});
    m_steps.push_back({QStringLiteral("clear"), [freeze] { freeze->clear(); },
                       [commandDone, frozenCount] {
                           if (const QString done = commandDone("Clear freeze")(); !done.isEmpty()) {
                               return done;
                           }
                           return frozenCount(false) == 0
                                      ? QString()
                                      : QStringLiteral("Clear Freeze left frozen vertices");
                       },
                       Picture::Changes, QString(), QStringLiteral("plain")});
    // A bump facing the camera, as a stroke would make it (recorded on the history).
    m_steps.push_back({QStringLiteral("bump"),
                       [this, levels] {
                           const Camera& camera = m_window->viewport()->camera();
                           const Vec3 centre = normalize(normalize(camera.eye()) + camera.right() * 0.4f);
                           levels->editActiveLevel([centre](const MultiresMesh& m, std::size_t level) {
                               const Mesh& shown = m.level(level);
                               const std::vector<TangentFrame>& frames = m.levelData(level).frames;
                               LevelController::ScriptedEdit bump;
                               for (uint32_t v = 0; v < shown.positions.size(); ++v) {
                                   const float s = length(shown.positions[v] - centre) / 0.45f;
                                   if (s < 1.0f) {
                                       bump.vertices.push_back(v);
                                       bump.positions.push_back(shown.positions[v] +
                                                                frames[v].normal * (0.25f * (1 - s * s)));
                                   }
                               }
                               return bump;
                           });
                       },
                       [this] { return idle(); }, Picture::Changes, QStringLiteral("bump")});
    m_steps.push_back(
        {QStringLiteral("by-curvature"), [freeze] { freeze->freezeByCurvature(kCurvature); },
         [this, commandDone, frozenCount, mesh] {
             if (const QString done = commandDone("Freeze by curvature")(); !done.isEmpty()) {
                 return done;
             }
             const std::size_t frozen = frozenCount(true);
             const std::size_t all = mesh().active().positions.size();
             m_log << QStringLiteral("%1 of %2 vertices frozen by curvature").arg(frozen).arg(all);
             return frozen > 50 && frozen * 4 < all
                        ? QString()
                        : QStringLiteral("Freeze by Curvature froze %1 of %2 vertices").arg(frozen).arg(all);
         },
         Picture::Changes, QStringLiteral("curvature")});
    // Everything back from the history, one command at a time.
    m_steps.push_back({QStringLiteral("undo-all"), [levels] { levels->undo(); },
                       [this, levels, mesh, frozenCount] {
                           if (levels->busy()) {
                               return QStringLiteral("wait");
                           }
                           if (levels->history().index() > 0) {
                               levels->undo();
                               return QStringLiteral("wait");
                           }
                           if (frozenCount(false) != 0 ||
                               mesh().active().positions.size() != m_startPositions.size() ||
                               std::memcmp(mesh().active().positions.data(), m_startPositions.data(),
                                           m_startPositions.size() * sizeof(Vec3)) != 0) {
                               return QStringLiteral("undoing everything did not restore the level");
                           }
                           return QString();
                       },
                       Picture::Changes, QString(), QStringLiteral("plain")});
}

void FreezeSmokeTest::onFramePresented() {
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
            finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, the sphere could not be shown: %1")
                                                   .arg(m_log.join(QStringLiteral(", "))));
            return;
        }
        QTimer::singleShot(0, this, &FreezeSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && m_window->viewport()->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &FreezeSmokeTest::captureDone);
    }
}

void FreezeSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void FreezeSmokeTest::poll() {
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
    // A frame drawn after the command's patch: two requests, then the readback.
    VulkanViewport* viewport = m_window->viewport();
    viewport->requestReadback();
    m_captureRequested = true;
    viewport->requestUpdate();
}

void FreezeSmokeTest::captureDone() {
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
    if (step.picture == Picture::Same && changed > kSameAtMost) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': the picture changed (%2 %)")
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
    if (step.inspect) {
        if (const QString problem = step.inspect(image); !problem.isEmpty()) {
            finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': %2").arg(step.name, problem));
            return;
        }
    }
    if (!step.savedAs.isEmpty()) {
        m_saved.emplace_back(step.savedAs, image.pixels);
        if (!m_outputDirectory.isEmpty()) {
            QImage png(image.width, image.height, QImage::Format_RGB888);
            for (int y = 0; y < image.height; ++y) {
                for (int x = 0; x < image.width; ++x) {
                    const render::Rgb8 c = image.at(x, y);
                    png.setPixel(x, y, qRgb(c.r, c.g, c.b));
                }
            }
            const QString path = QDir(m_outputDirectory)
                                     .filePath(QStringLiteral("freeze_%1_%2.png")
                                                   .arg(m_step, 2, 10, QLatin1Char('0'))
                                                   .arg(step.savedAs));
            if (!png.save(path)) {
                spdlog::warn("Could not save {}", path.toStdString());
            }
        }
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
    finish(SmokeResult::Pass, QStringLiteral("PASS, %1 freeze steps: %2")
                                  .arg(m_steps.size())
                                  .arg(m_log.join(QStringLiteral(", "))));
}

void FreezeSmokeTest::finish(SmokeResult result, const QString& message) {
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
