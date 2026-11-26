#include "app/smoke_layers.h"

#include "app/layer_controller.h"
#include "app/layers_dock.h"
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
#include <QListWidget>
#include <QScrollArea>
#include <QScrollBar>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <numeric>

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 240'000;
constexpr double kChangedAtLeast = 0.005; // 0.5 % of pixels differ: "the picture changed"
constexpr double kSameAtMost = 0.001;     // at most 0.1 % differ: "the same picture"
constexpr std::size_t kTopLevel = 5;
constexpr std::size_t kEditLevel = 1;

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

// The Layers panel, made short (as QA had it at 1920x1080 and 150 %), lists
// `rows` rows and shows the current one on screen, selected. QA 2026-10: in a short panel
// the scrolled-down panel hid the list's top, so it looked empty after an undo, or showed
// only Base while a layer was current.
QString layersListShows(MainWindow* window, int rows) {
    LayersDock* dock = window->layersDock();
    dock->show();
    dock->raise();
    window->resizeDocks({dock}, {300}, Qt::Vertical); // QA's panel, about 350 with its tabs
    QCoreApplication::processEvents();
    // Scrolled to the bottom, as Tab to the lowest button, or a mnemonic, scrolls it.
    for (QScrollArea* area : dock->findChildren<QScrollArea*>()) {
        area->verticalScrollBar()->setValue(area->verticalScrollBar()->maximum());
    }
    QCoreApplication::processEvents();
    const QListWidget* list = dock->list();
    if (list->count() != rows) {
        return QStringLiteral("the Layers panel lists %1 rows, not %2").arg(list->count()).arg(rows);
    }
    const QListWidgetItem* current = list->currentItem();
    if (current == nullptr || !current->isSelected()) {
        return QStringLiteral("the Layers panel has no current, selected row");
    }
    const QRect rect = list->visualItemRect(current);
    if (!list->viewport()->visibleRegion().contains(rect.center())) {
        return QStringLiteral(
                   "the Layers panel's current row (%1) is not on screen (panel %2 high, list %3 at "
                   "%4, %5 rows' room)")
            .arg(current->text())
            .arg(dock->height())
            .arg(list->height())
            .arg(list->mapTo(dock, QPoint(0, 0)).y())
            .arg(list->viewport()->height() / std::max(1, list->sizeHintForRow(0)));
    }
    return {};
}

bool sameBits(const std::vector<Vec3>& a, const std::vector<Vec3>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(Vec3)) == 0;
}

std::vector<Vec3> denseOffsets(const SparseOffsets& offsets) {
    std::vector<Vec3> values(offsets.vertexCount());
    for (uint32_t v = 0; v < values.size(); ++v) {
        values[v] = offsets.at(v);
    }
    return values;
}

} // namespace

LayersSmokeTest::LayersSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(20);
    connect(&m_poll, &QTimer::timeout, this, &LayersSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &LayersSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
}

void LayersSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->viewport()->requestUpdate();
}

// A 96-quad sphere with five levels (98 304 quads at level 5), shown at level 5.
bool LayersSmokeTest::load() {
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"sphere", makeQuadSphere(4), true});
    MultiresMesh& mesh = scene->objects.front().mesh;
    for (std::size_t k = 0; k < kTopLevel; ++k) {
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

QString LayersSmokeTest::idleAt(std::size_t level) const {
    if (m_window->levels()->busy() || m_window->lighting()->environmentBusy() ||
        m_window->viewport()->scene() == nullptr) {
        return QStringLiteral("wait");
    }
    const MultiresMesh& mesh = m_window->viewport()->scene()->objects.front().mesh;
    if (mesh.activeLevel() != level) {
        return QStringLiteral("level %1 shown, expected %2").arg(mesh.activeLevel()).arg(level);
    }
    return {};
}

void LayersSmokeTest::buildSteps() {
    LevelController* levels = m_window->levels();
    LayerController* layers = m_window->layers();
    const auto mesh = [this]() -> const MultiresMesh& {
        return m_window->viewport()->scene()->objects.front().mesh;
    };
    const auto topCommand = [levels]() -> std::string {
        const UndoStack& history = levels->history();
        return history.index() == 0 ? std::string() : history.command(history.index() - 1).label();
    };

    m_steps.push_back({QStringLiteral("level-5"), [] {}, [this] { return idleAt(kTopLevel); }, Picture::Any,
                       QStringLiteral("level5-plain")});
    m_steps.push_back({QStringLiteral("new-layer"), [layers] { layers->newLayer(); },
                       [this, mesh, layers] {
                           if (const QString idle = idleAt(kTopLevel); !idle.isEmpty()) {
                               return idle;
                           }
                           const LayerStack& stack = mesh().layers(kTopLevel);
                           if (stack.layers.size() != 1 || layers->currentLayer() != stack.layers[0].id) {
                               return QStringLiteral("New Layer did not add a current layer");
                           }
                           if (const QString shown = layersListShows(m_window, 2); !shown.isEmpty()) {
                               return shown;
                           }
                           m_layer = stack.layers[0].id;
                           return QString();
                       },
                       Picture::Same, QString(), QStringLiteral("level5-plain")});
    // Ripples into the layer, as a stroke on it would (recorded on the history).
    m_steps.push_back({QStringLiteral("sculpt-into-layer"),
                       [this, levels] {
                           const uint32_t layer = m_layer;
                           levels->editActiveLevel([layer](const MultiresMesh& m, std::size_t level) {
                               const Mesh& shown = m.level(level);
                               const std::vector<TangentFrame>& frames = m.levelData(level).frames;
                               LevelController::ScriptedEdit ripples;
                               ripples.layer = layer;
                               for (uint32_t v = 0; v < shown.positions.size(); ++v) {
                                   const Vec3 p = shown.positions[v];
                                   const float wave = std::sin(30.0f * p.x) * std::sin(30.0f * p.y);
                                   ripples.vertices.push_back(v);
                                   ripples.positions.push_back(p + frames[v].normal * (0.015f * wave));
                               }
                               return ripples;
                           });
                       },
                       [this, mesh, topCommand] {
                           if (const QString idle = idleAt(kTopLevel); !idle.isEmpty()) {
                               return idle;
                           }
                           if (topCommand() != "sculpt") {
                               return QStringLiteral("the layer edit is not on the history");
                           }
                           const MultiresLevel& level = mesh().levelData(kTopLevel);
                           if (level.layers.find(m_layer)->offsets.nonZeroVertices().size() < 1000 ||
                               !std::all_of(level.detail.begin(), level.detail.end(),
                                            [](Vec3 d) { return !isNonZero(d); })) {
                               return QStringLiteral("the edit did not go into the layer alone");
                           }
                           return QString();
                       },
                       Picture::Changes, QStringLiteral("level5-layer")});
    // Mute: only the layer's leaves are patched; the frame must be the one before it.
    m_steps.push_back({QStringLiteral("hide-layer"), [this, layers] { layers->setVisible(m_layer, false); },
                       [this, topCommand] {
                           if (const QString idle = idleAt(kTopLevel); !idle.isEmpty()) {
                               return idle;
                           }
                           return topCommand() == "Hide layer"
                                      ? QString()
                                      : QStringLiteral("Hide Layer is not on the history");
                       },
                       Picture::Changes, QStringLiteral("level5-hidden"), QStringLiteral("level5-plain")});
    m_steps.push_back({QStringLiteral("show-layer"), [this, layers] { layers->setVisible(m_layer, true); },
                       [this] { return idleAt(kTopLevel); }, Picture::Changes, QString(),
                       QStringLiteral("level5-layer")});
    m_steps.push_back({QStringLiteral("opacity-50"), [this, layers] { layers->setOpacity(m_layer, 50); },
                       [this] { return idleAt(kTopLevel); }, Picture::Changes,
                       QStringLiteral("level5-half")});
    m_steps.push_back({QStringLiteral("opacity-100"), [this, layers] { layers->setOpacity(m_layer, 100); },
                       [this, mesh] {
                           if (const QString idle = idleAt(kTopLevel); !idle.isEmpty()) {
                               return idle;
                           }
                           m_layerBefore = denseOffsets(mesh().layers(kTopLevel).find(m_layer)->offsets);
                           m_smoothedBefore = mesh().levelData(kTopLevel).smoothed;
                           return QString();
                       },
                       Picture::Changes, QString(), QStringLiteral("level5-layer")});
    for (std::size_t level = kTopLevel - 1; level >= kEditLevel; --level) {
        m_steps.push_back({QStringLiteral("step-down-%1").arg(level), [levels] { levels->stepDown(); },
                           [this, level] { return idleAt(level); }, Picture::Any});
    }
    // PRD M3: edit level 1 (a bump on the side facing the camera's right).
    m_steps.push_back({QStringLiteral("edit-level-1"),
                       [this, levels] {
                           const Camera& camera = m_window->viewport()->camera();
                           const Vec3 centre = normalize(normalize(camera.eye()) + camera.right() * 1.2f);
                           levels->editActiveLevel([centre](const MultiresMesh& m, std::size_t level) {
                               const Mesh& shown = m.level(level);
                               const std::vector<TangentFrame>& frames = m.levelData(level).frames;
                               LevelController::ScriptedEdit bump;
                               for (uint32_t v = 0; v < shown.positions.size(); ++v) {
                                   const float s = length(shown.positions[v] - centre) / 0.7f;
                                   if (s < 1.0f) {
                                       bump.vertices.push_back(v);
                                       bump.positions.push_back(shown.positions[v] +
                                                                frames[v].normal * (0.3f * (1 - s * s)));
                                   }
                               }
                               return bump;
                           });
                       },
                       [this] { return idleAt(kEditLevel); }, Picture::Changes,
                       QStringLiteral("level1-after-edit")});
    for (std::size_t level = kEditLevel + 1; level <= kTopLevel; ++level) {
        m_steps.push_back({QStringLiteral("step-up-%1").arg(level), [levels] { levels->stepUp(); },
                           [this, level] { return idleAt(level); }, Picture::Any,
                           level == kTopLevel ? QStringLiteral("level5-after-level1-edit") : QString()});
    }
    // The numbers behind the picture (PRD M3 numeric half, in the app).
    m_steps.push_back(
        {QStringLiteral("layer-preserved"), [] {},
         [this, mesh] {
             const MultiresLevel& level = mesh().levelData(kTopLevel);
             const SculptLayer* layer = level.layers.find(m_layer);
             if (layer == nullptr || !sameBits(denseOffsets(layer->offsets), m_layerBefore)) {
                 return QStringLiteral("the layer's offsets changed");
             }
             std::size_t moved = 0;
             for (uint32_t v = 0; v < level.mesh->positions.size(); ++v) {
                 const Vec3 expected = levelFinal(level, v);
                 if (std::memcmp(&expected, &level.mesh->positions[v], sizeof(Vec3)) != 0) {
                     return QStringLiteral("vertex %1 does not follow the new surface").arg(v);
                 }
                 moved += length(level.smoothed[v] - m_smoothedBefore[v]) > 1e-3f ? 1 : 0;
             }
             m_log
                 << QStringLiteral("layer bit-identical; %1 level-5 vertices moved with level 1").arg(moved);
             return moved > 1000 ? QString() : QStringLiteral("the level-1 edit did not reach level 5");
         },
         Picture::Same});
    // Everything back from the history, one command at a time.
    m_steps.push_back({QStringLiteral("undo-all"), [levels] { levels->undo(); },
                       [this, levels, mesh] {
                           if (levels->busy()) {
                               return QStringLiteral("wait");
                           }
                           if (levels->history().index() > 0) {
                               levels->undo();
                               return QStringLiteral("wait");
                           }
                           if (mesh().activeLevel() != kTopLevel) {
                               levels->stepUp();
                               return QStringLiteral("wait");
                           }
                           if (!mesh().layers(kTopLevel).layers.empty() ||
                               !sameBits(mesh().active().positions, m_startPositions)) {
                               return QStringLiteral(
                                   "undoing everything did not restore level 5 bit for bit");
                           }
                           return layersListShows(m_window, 1); // Base alone, after the undo
                       },
                       Picture::Changes, QString(), QStringLiteral("level5-plain")});
}

void LayersSmokeTest::onFramePresented() {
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
        QTimer::singleShot(0, this, &LayersSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && m_window->viewport()->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &LayersSmokeTest::captureDone);
    }
}

void LayersSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void LayersSmokeTest::poll() {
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

void LayersSmokeTest::captureDone() {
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
                                     .filePath(QStringLiteral("layers_%1_%2.png")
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
    finish(
        SmokeResult::Pass,
        QStringLiteral("PASS, %1 layer steps: %2").arg(m_steps.size()).arg(m_log.join(QStringLiteral(", "))));
}

void LayersSmokeTest::finish(SmokeResult result, const QString& message) {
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
