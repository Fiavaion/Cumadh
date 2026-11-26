#include "app/help/tutorial_controller.h"

#include "app/alpha_shelf.h"
#include "app/app_settings.h"
#include "app/help/tutorial_dock.h"
#include "app/layer_controller.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/project_controller.h"
#include "app/stamp_dock.h"
#include "app/stroke_controller.h"
#include "app/symmetry_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/multires/multires_mesh.h"
#include "core/multires/sculpt_layers.h"
#include "core/scene/scene.h"
#include "paint/channel_stack.h"

#include <QDir>
#include <QEvent>
#include <QStatusBar>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace cumadh::app {
namespace {

// A wheel event this recent still owns the camera changes it caused.
constexpr qint64 kWheelWindowMs = 400;

bool differs(float a, float b, float tolerance) { return std::abs(a - b) > tolerance; }

} // namespace

TutorialController::TutorialController(MainWindow* window) : QObject(window), m_window(window) {
    m_clock.start();
    m_dock = new TutorialDock(this, window);
    window->addDockWidget(Qt::LeftDockWidgetArea, m_dock);
    if (window->stampDock() != nullptr) {
        window->tabifyDockWidget(window->stampDock(), m_dock); // the left column, in its tab group
    }
    m_dock->hide();

    VulkanViewport* viewport = window->viewport();
    // Observes only: navigation counts as such while a button is held or just after a wheel
    // turn, so framing on import or a bookmark is not taken for the user's tumble.
    viewport->installEventFilter(this);
    connect(viewport, &VulkanViewport::cameraChanged, this, &TutorialController::onCameraChanged);
    connect(viewport, &VulkanViewport::sceneChanged, this, &TutorialController::scheduleEvaluate);
    connect(viewport, &VulkanViewport::objectLevelChanged, this, &TutorialController::scheduleEvaluate);
    LevelController* levels = window->levels();
    connect(levels, &LevelController::levelsChanged, this, &TutorialController::scheduleEvaluate);
    connect(levels, &LevelController::historyChanged, this, &TutorialController::scheduleEvaluate);
    connect(levels, &LevelController::busyChanged, this, &TutorialController::scheduleEvaluate);
    StrokeController* strokes = window->strokes();
    connect(strokes, &StrokeController::brushChanged, this, &TutorialController::scheduleEvaluate);
    connect(strokes, &StrokeController::settingsChanged, this, &TutorialController::scheduleEvaluate);
    connect(strokes, &StrokeController::strokeStateChanged, this, &TutorialController::scheduleEvaluate);
    connect(window->symmetry(), &SymmetryController::choiceChanged, this,
            &TutorialController::scheduleEvaluate);
    connect(window->layers(), &LayerController::layersChanged, this, &TutorialController::scheduleEvaluate);
    connect(window->layers(), &LayerController::currentLayerChanged, this,
            &TutorialController::scheduleEvaluate);
    connect(window->paint(), &PaintController::modeChanged, this, &TutorialController::scheduleEvaluate);
    connect(window->paint(), &PaintController::layersChanged, this, &TutorialController::scheduleEvaluate);
    connect(window->project(), &ProjectController::saved, this, [this](bool ok, const QString&) {
        if (ok) {
            ++m_counts.saves;
            scheduleEvaluate();
        }
    });
}

QString TutorialController::scenePath() {
    return QDir(defaultAssetsDirectory()).filePath(QStringLiteral("tutorial/tutorial_head.obj"));
}

QString TutorialController::firstRunKey() { return QStringLiteral("tutorial/firstRunDone"); }

bool TutorialController::startIfFirstRun() {
    QSettings settings = appSettings();
    if (settings.value(firstRunKey(), false).toBool()) {
        return false;
    }
    settings.setValue(firstRunKey(), true);
    settings.sync();
    restart();
    return true;
}

void TutorialController::start() {
    if (m_active && !m_progress.finished()) {
        m_dock->show(); // resume where the user closed the panel
        m_dock->raise();
        return;
    }
    startOver();
}

void TutorialController::startOver() {
    // Opening the scene replaces the current one: unsaved changes are offered a save first
    // (ADR-020); a save chosen there runs in the background and comes back here.
    if (!m_window->project()->maybeSave([this] { startOver(); })) {
        return;
    }
    restart();
}

void TutorialController::restart() {
    QString error;
    m_sceneError.clear();
    if (m_window->importMeshFile(scenePath(), &error)) {
        // Opened, not edited: unmodified until the user's first change, so quitting at once
        // asks nothing and autosave leaves the untouched scene alone.
        m_window->project()->markUnmodified();
    } else {
        m_sceneError = error;
        m_window->statusBar()->showMessage(error, 15'000);
    }
    m_active = true;
    resetCounters();
    m_progress.restart(snapshot());
    m_dock->show();
    m_dock->raise();
    emit progressChanged();
}

void TutorialController::back() {
    if (!m_active || !idle()) {
        return;
    }
    m_progress.back(snapshot());
    emit progressChanged();
}

void TutorialController::skip() {
    if (!m_active || !idle()) {
        return;
    }
    m_progress.skip(snapshot());
    emit progressChanged();
}

void TutorialController::resetCounters() {
    m_counts = tutorial::State{};
    m_lastCamera = m_window->viewport()->camera();
    m_strokeTotal = m_window->strokes()->totals().strokes;
    m_lastLevelCount = 0;
    m_lastShownLevel = 0;
    if (const std::optional<std::size_t> object = m_window->levels()->targetObject()) {
        const MultiresMesh& mesh = m_window->viewport()->scene()->objects[*object].mesh;
        m_lastLevelCount = mesh.levelCount();
        m_lastShownLevel = mesh.activeLevel();
    }
}

bool TutorialController::idle() const {
    return m_window->levels()->idle() && !m_window->strokes()->strokeInProgress() &&
           !m_window->project()->busy();
}

bool TutorialController::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick: m_buttonHeld = true; break;
    case QEvent::MouseButtonRelease: m_buttonHeld = false; break;
    case QEvent::Wheel: m_lastWheelMs = m_clock.elapsed(); break;
    default: break;
    }
    return QObject::eventFilter(watched, event);
}

void TutorialController::onCameraChanged() {
    const Camera& camera = m_window->viewport()->camera();
    const bool userInput =
        m_buttonHeld || (m_lastWheelMs >= 0 && m_clock.elapsed() - m_lastWheelMs <= kWheelWindowMs);
    if (m_active && userInput) {
        // §2: a tumble turns the view (its focus may move with an off-centre pivot); a dolly or
        // a wheel zoom changes the distance (a zoom toward the cursor also moves the focus); a
        // track moves only the focus.
        const float scale = std::max(m_lastCamera.distance, 1e-6f);
        if (differs(camera.yaw, m_lastCamera.yaw, 1e-4f) ||
            differs(camera.pitch, m_lastCamera.pitch, 1e-4f)) {
            ++m_counts.orbits;
        } else if (differs(camera.distance, m_lastCamera.distance, 1e-4f * scale)) {
            ++m_counts.zooms;
        } else if (length(camera.focus - m_lastCamera.focus) > 1e-4f * scale) {
            ++m_counts.pans;
        }
    }
    m_lastCamera = camera;
    scheduleEvaluate();
}

void TutorialController::scheduleEvaluate() {
    if (!m_active || m_evaluatePending) {
        return;
    }
    m_evaluatePending = true;
    QTimer::singleShot(0, this, [this] {
        m_evaluatePending = false;
        evaluate();
    });
}

tutorial::State TutorialController::snapshot() {
    StrokeController* strokes = m_window->strokes();
    PaintController* paint = m_window->paint();

    // Strokes finished since the last look, by what the app was doing when they ended.
    const uint64_t total = strokes->totals().strokes;
    if (total > m_strokeTotal) {
        const uint64_t finished = total - m_strokeTotal;
        if (paint->paintMode()) {
            m_counts.paintStrokes += finished;
        } else if (strokes->brush() != sculpt::BrushKind::Freeze) {
            m_counts.sculptStrokes += finished;
            if (m_window->symmetry()->choice() != SymmetryController::Choice::Off) {
                m_counts.symmetricStrokes += finished;
            }
        }
    }
    m_strokeTotal = total;

    tutorial::State state = m_counts;
    state.paintMode = paint->paintMode();
    state.sculptBrush = strokes->brush() == sculpt::BrushKind::Sculpt && !state.paintMode;
    const sculpt::BrushPreset& sculptPreset = strokes->preset(sculpt::BrushKind::Sculpt);
    state.sculptSize = sculptPreset.size;
    state.sculptStrength = sculptPreset.strength;
    if (const paint::ChannelStack* stack = paint->stack()) {
        state.paintLayers = stack->layers().size();
    }
    if (const LayerStack* layers = m_window->layers()->layers()) {
        state.sculptLayers = layers->layers.size();
        const uint32_t current = m_window->layers()->currentLayer();
        for (const SculptLayer& layer : layers->layers) {
            if (layer.id == current) {
                state.layerOpacity = static_cast<int>(std::lround(layer.opacity * 100.0f));
            }
        }
    }
    if (const std::optional<std::size_t> object = m_window->levels()->targetObject()) {
        const MultiresMesh& mesh = m_window->viewport()->scene()->objects[*object].mesh;
        state.levelCount = mesh.levelCount();
        // §8 Page Up / Page Down: the shown level moved while no level was added or deleted.
        if (mesh.levelCount() == m_lastLevelCount && mesh.activeLevel() != m_lastShownLevel) {
            ++m_counts.levelSteps;
            state.levelSteps = m_counts.levelSteps;
        }
        m_lastLevelCount = mesh.levelCount();
        m_lastShownLevel = mesh.activeLevel();
        const std::vector<float>& freeze = mesh.active().freeze;
        state.frozenVertices = static_cast<std::size_t>(
            std::count_if(freeze.begin(), freeze.end(), [](float f) { return f != 0.0f; }));
    }
    return state;
}

void TutorialController::evaluate() {
    if (!m_active || m_progress.finished() || !idle()) {
        return; // busyChanged or strokeStateChanged brings it back when the app is idle
    }
    const std::size_t step = m_progress.current();
    if (m_progress.update(snapshot())) {
        emit stepCompleted(step);
        emit progressChanged();
    }
}

} // namespace cumadh::app
