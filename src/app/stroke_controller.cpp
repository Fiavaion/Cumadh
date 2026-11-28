#include "app/stroke_controller.h"

#include "app/alpha_shelf.h"
#include "app/guide_controller.h"
#include "app/layer_controller.h"
#include "app/level_controller.h"
#include "app/paint_controller.h"
#include "app/stencil_controller.h"
#include "app/symmetry_controller.h"
#include "app/viewport/pointer_input.h"
#include "app/viewport/viewport_navigator.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"
#include "core/scene/scene.h"
#include "core/undo/guide_commands.h"
#include "platform/crash_handler.h"
#include "sculpt/stroke_fixture.h"

#include <QEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace cumadh::app {
namespace {

input::Modifiers toModifiers(Qt::KeyboardModifiers modifiers) {
    input::Modifiers result = input::NoModifier;
    if (modifiers & Qt::ShiftModifier) {
        result |= input::Shift;
    }
    if (modifiers & Qt::ControlModifier) {
        result |= input::Ctrl;
    }
    if (modifiers & Qt::AltModifier) {
        result |= input::Alt;
    }
    if (modifiers & Qt::MetaModifier) {
        result |= input::Meta;
    }
    return result;
}

// PointerSample button bits (pointer_sample.h).
constexpr uint8_t kLeft = 1;
constexpr uint8_t kRight = 2;
constexpr uint8_t kMiddle = 4;

// Horizontal drag to value: a pixel per pixel of Size, a quarter point of Strength.
constexpr float kStrengthPerPixel = 0.25f;

} // namespace

QString brushName(sculpt::BrushKind brush) {
    switch (brush) {
    case sculpt::BrushKind::Sculpt: return StrokeController::tr("Sculpt");
    case sculpt::BrushKind::Smooth: return StrokeController::tr("Smooth");
    case sculpt::BrushKind::Grab: return StrokeController::tr("Grab");
    case sculpt::BrushKind::Pinch: return StrokeController::tr("Pinch");
    case sculpt::BrushKind::Flatten: return StrokeController::tr("Flatten");
    case sculpt::BrushKind::Foamy: return StrokeController::tr("Foamy");
    case sculpt::BrushKind::Spray: return StrokeController::tr("Spray");
    case sculpt::BrushKind::Repeat: return StrokeController::tr("Repeat");
    case sculpt::BrushKind::Imprint: return StrokeController::tr("Imprint");
    case sculpt::BrushKind::Wax: return StrokeController::tr("Wax");
    case sculpt::BrushKind::Scrape: return StrokeController::tr("Scrape");
    case sculpt::BrushKind::Fill: return StrokeController::tr("Fill");
    case sculpt::BrushKind::Knife: return StrokeController::tr("Knife");
    case sculpt::BrushKind::Smear: return StrokeController::tr("Smear");
    case sculpt::BrushKind::Bulge: return StrokeController::tr("Bulge");
    case sculpt::BrushKind::Amplify: return StrokeController::tr("Amplify");
    case sculpt::BrushKind::Contrast: return StrokeController::tr("Contrast");
    case sculpt::BrushKind::Freeze: return StrokeController::tr("Freeze");
    }
    return {};
}

StrokeController::StrokeController(VulkanViewport* viewport, ViewportNavigator* navigator,
                                   PointerInputRecorder* input, LevelController* levels, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_navigator(navigator), m_input(input), m_levels(levels) {
    for (std::size_t k = 0; k < sculpt::kBrushKindCount; ++k) {
        m_presets[k] = sculpt::defaultBrushPreset(static_cast<sculpt::BrushKind>(k));
    }
    // The worker's callbacks run on its thread: the patch sink queues for the render
    // thread directly; a finished stroke comes back here as a queued call (dropped if
    // this controller is gone by then).
    m_worker = std::make_unique<sculpt::StrokeWorker>(
        m_viewport->patchSink(), [this](sculpt::StrokeOutcome& outcome) {
            auto finished = std::make_shared<sculpt::StrokeOutcome>(std::move(outcome));
            QMetaObject::invokeMethod(
                this, [this, finished] { onStrokeFinished(*finished); }, Qt::QueuedConnection);
        });
    // The worker's first job, on its own thread: a stack overflow there still gets a crash
    // file (TD-045; sculpt/ may not call platform/ itself).
    m_worker->run([] { platform::prepareThreadForCrashes(); }, nullptr, nullptr);
    m_levels->setStrokeBusy([this] { return strokeInProgress(); });
    connect(m_input, &PointerInputRecorder::recorded, this, &StrokeController::onRecorded);
    m_viewport->installEventFilter(this);
}

StrokeController::~StrokeController() {
    // The level controller may be gone already: queued records are dropped, not
    // delivered (MainWindow calls shutDown() first, which records them).
    joinWorker();
}

void StrokeController::shutDown() {
    joinWorker();
    QCoreApplication::sendPostedEvents(this); // the queued "finished" calls: their undo records
}

void StrokeController::joinWorker() {
    if (m_worker) {
        endStroke();
        m_worker->waitUntilIdle();
        m_worker.reset(); // joined
    }
}

void StrokeController::setPaint(PaintController* paint) {
    m_paint = paint;
    // The active brush changes with the mode and the paint brush: the panels and the
    // cursor show the new one's settings.
    const auto refresh = [this] {
        emit settingsChanged();
        updateCursor();
    };
    connect(m_paint, &PaintController::modeChanged, this, refresh);
    connect(m_paint, &PaintController::brushChanged, this, refresh);
    connect(m_paint, &PaintController::settingsChanged, this, refresh);
}

void StrokeController::runOnWorker(std::function<void()> job) {
    if (m_worker) {
        m_worker->run(std::move(job), m_viewport->sharedMeshLock(), m_viewport->sharedScene());
    }
}

sculpt::BrushPreset& StrokeController::currentPreset() {
    if (m_paint != nullptr && m_paint->paintMode()) {
        return m_paint->currentPreset();
    }
    return m_presets[static_cast<std::size_t>(m_brush)];
}

const sculpt::BrushPreset& StrokeController::activePreset() const {
    if (m_paint != nullptr && m_paint->paintMode()) {
        return m_paint->currentPreset();
    }
    return m_presets[static_cast<std::size_t>(m_brush)];
}

void StrokeController::setBrush(sculpt::BrushKind brush) {
    if (m_paint != nullptr) {
        m_paint->setPaintMode(false); // a sculpt brush sculpts
    }
    if (m_guides != nullptr) {
        m_guides->setDrawMode(false);
    }
    if (brush != m_brush) {
        m_brush = brush;
        emit brushChanged(brush);
        emit settingsChanged();
        updateCursor();
    }
}

void StrokeController::setSpacing(float fraction) {
    sculpt::BrushPreset& preset = currentPreset();
    const float value =
        std::clamp(fraction, sculpt::BrushPreset::kMinSpacing, sculpt::BrushPreset::kMaxSpacing);
    if (value != preset.spacing) {
        preset.spacing = value;
        emit settingsChanged();
    }
}

void StrokeController::setSteadyStroke(bool on) {
    sculpt::BrushPreset& preset = currentPreset();
    if (on != preset.steadyStroke) {
        preset.steadyStroke = on;
        emit settingsChanged();
    }
}

void StrokeController::setSteadyStrokeDistance(float pixels) {
    sculpt::BrushPreset& preset = currentPreset();
    const float value = std::clamp(std::round(pixels), 0.0f, sculpt::BrushPreset::kMaxSteadyStrokeDistance);
    if (value != preset.steadyStrokeDistance) {
        preset.steadyStrokeDistance = value;
        emit settingsChanged();
    }
}

void StrokeController::setSmoothing(float pixels) {
    sculpt::BrushPreset& preset = currentPreset();
    const float value = std::clamp(std::round(pixels), 0.0f, sculpt::BrushPreset::kMaxSmoothing);
    if (value != preset.smoothing) {
        preset.smoothing = value;
        emit settingsChanged();
    }
}

void StrokeController::setFalloff(const sculpt::FalloffCurve& curve) {
    sculpt::BrushPreset& preset = currentPreset();
    if (!(curve == preset.falloff)) {
        preset.falloff = curve;
        emit settingsChanged();
    }
}

void StrokeController::setSizeOnPressure(const sculpt::PressureMapping& mapping) {
    sculpt::BrushPreset& preset = currentPreset();
    if (!(mapping == preset.sizeOnPressure)) {
        preset.sizeOnPressure = mapping;
        emit settingsChanged();
    }
}

void StrokeController::setStrengthOnPressure(const sculpt::PressureMapping& mapping) {
    sculpt::BrushPreset& preset = currentPreset();
    if (!(mapping == preset.strengthOnPressure)) {
        preset.strengthOnPressure = mapping;
        emit settingsChanged();
    }
}

void StrokeController::setStamp(const sculpt::StampOptions& stamp) {
    using sculpt::StampOptions;
    sculpt::StampOptions value = stamp;
    value.angle = std::clamp(value.angle, -StampOptions::kMaxAngle, StampOptions::kMaxAngle);
    value.scale = std::clamp(value.scale, 0.01f, StampOptions::kMaxScale);
    value.randomRotation = std::clamp(value.randomRotation, 0.0f, StampOptions::kMaxRandomRotation);
    value.randomScale = std::clamp(value.randomScale, 0.0f, StampOptions::kMaxRandomScale);
    value.randomStrength = std::clamp(value.randomStrength, 0.0f, 1.0f);
    value.fade = std::clamp(value.fade, 0.0f, 1.0f);
    value.spacing =
        std::clamp(value.spacing, sculpt::BrushPreset::kMinSpacing, sculpt::BrushPreset::kMaxSpacing);
    sculpt::BrushPreset& preset = currentPreset();
    if (!(value == preset.stamp)) {
        preset.stamp = value;
        emit settingsChanged();
    }
}

bool StrokeController::applyPreset(const sculpt::BrushPreset& preset) {
    const std::optional<sculpt::BrushKind> kind = sculpt::brushKindFromId(preset.brush);
    if (!kind) {
        return false;
    }
    m_presets[static_cast<std::size_t>(*kind)] = preset;
    if (*kind != m_brush) {
        setBrush(*kind); // emits settingsChanged
    } else {
        emit settingsChanged();
        updateCursor();
    }
    return true;
}

void StrokeController::setSize(float pixels) {
    sculpt::BrushPreset& preset = currentPreset();
    const float size = std::clamp(std::round(pixels), 1.0f, sculpt::BrushPreset::kMaxSize);
    if (size != preset.size) {
        preset.size = size;
        emit settingsChanged();
        updateCursor();
    }
}

void StrokeController::setStrength(float strength) {
    sculpt::BrushPreset& preset = currentPreset();
    const float value = std::clamp(std::round(strength), 0.0f, 100.0f);
    if (value != preset.strength) {
        preset.strength = value;
        emit settingsChanged();
    }
}

void StrokeController::armSizeAdjust() {
    m_armed = Adjust::Size;
    emit message(tr("Drag left or right in the viewport to change the brush size."));
}

void StrokeController::armStrengthAdjust() {
    m_armed = Adjust::Strength;
    emit message(tr("Drag left or right in the viewport to change the brush strength."));
}

void StrokeController::waitForStrokes() {
    if (m_worker) {
        m_worker->waitUntilIdle();
    }
    QCoreApplication::sendPostedEvents(this); // the queued "finished" calls
}

bool StrokeController::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_viewport) {
        if (event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Alt) {
            endStroke(); // MUDBOX_PARITY §2: Alt pressed mid-stroke ends the stroke
            m_cursorHidden = true;
            updateCursor();
        } else if (event->type() == QEvent::KeyRelease &&
                   static_cast<QKeyEvent*>(event)->key() == Qt::Key_Alt) {
            m_cursorHidden = false;
            updateCursor();
        } else if (event->type() == QEvent::Leave) {
            m_cursorInside = false;
            updateCursor();
        } else if (event->type() == QEvent::MouseMove &&
                   static_cast<QMouseEvent*>(event)->buttons() == Qt::NoButton) {
            // A hovering mouse: the pointer recorder keeps only moves with a button down
            // (and pen hovers, which reach trackCursor), so the ring follows it from here.
            const auto* mouse = static_cast<QMouseEvent*>(event);
            m_cursorAt = mouse->position();
            m_cursorInside = true;
            m_cursorHidden = (mouse->modifiers() & Qt::AltModifier) != 0;
            updateCursor();
        } else if (event->type() == QEvent::KeyPress &&
                   static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
            m_armed = Adjust::None;
        } else if (event->type() == QEvent::FocusOut) {
            endStroke(); // the release will not come here
            m_adjusting = Adjust::None;
        }
    }
    return false; // observe only
}

void StrokeController::onRecorded() {
    const input::InputRecorder& recorder = m_input->recorder();
    const uint64_t total = recorder.totalRecorded();
    if (total < m_seen) { // cleared
        m_seen = total;
        return;
    }
    const auto fresh = static_cast<std::size_t>(std::min<uint64_t>(total - m_seen, recorder.size()));
    m_seen = total;
    for (std::size_t i = recorder.size() - fresh; i < recorder.size(); ++i) {
        handle(recorder.at(i));
    }
}

bool StrokeController::navigationClaims(uint8_t button, Qt::KeyboardModifiers modifiers) const {
    const input::MouseButton mouse = button == kLeft     ? input::MouseButton::Left
                                     : button == kMiddle ? input::MouseButton::Middle
                                                         : input::MouseButton::Right;
    const input::NavigationScheme& scheme = m_navigator->controller().scheme();
    const input::Modifiers mods = toModifiers(modifiers);
    return scheme.match(input::InputKind::Drag, mouse, mods) != input::NavAction::None ||
           scheme.match(input::InputKind::Click, mouse, mods) != input::NavAction::None;
}

void StrokeController::trackCursor(const input::PointerSample& sample, Qt::KeyboardModifiers modifiers) {
    m_cursorAt = QPointF(sample.position.x, sample.position.y);
    m_cursorInside = true;
    // A button held that neither sculpts nor adjusts the brush is navigating (or is a
    // button Cumadh does not use): no ring then, nor while Alt is held (§2).
    const bool buttonHeld = sample.phase != input::PointerPhase::Release && sample.buttons != 0;
    const bool navigating = buttonHeld && !m_pressed && m_adjusting == Adjust::None;
    m_cursorHidden = navigating || (modifiers & Qt::AltModifier) != 0;
    updateCursor();
}

void StrokeController::updateCursor() {
    if (m_cursorInside && !m_cursorHidden) {
        m_viewport->showBrushCursor(m_cursorAt, activePreset().size);
    } else {
        m_viewport->hideBrushCursor();
    }
}

void StrokeController::handle(const input::PointerSample& sample) {
    const Qt::KeyboardModifiers modifiers = QGuiApplication::keyboardModifiers();
    handleSample(sample, modifiers);
    trackCursor(sample, modifiers);
}

void StrokeController::handleSample(const input::PointerSample& sample, Qt::KeyboardModifiers modifiers) {
    switch (sample.phase) {
    case input::PointerPhase::Press: {
        if (m_pressed || m_adjusting != Adjust::None) {
            return; // a second button during a drag
        }
        const bool tip = (sample.buttons & kLeft) != 0;
        Adjust adjust = Adjust::None;
        if (m_armed != Adjust::None && tip) {
            adjust = m_armed;
        } else if ((modifiers & Qt::ControlModifier) && sample.buttons == kMiddle &&
                   !navigationClaims(kMiddle, modifiers)) {
            adjust = Adjust::Size; // §8 Ctrl+MMB drag
        } else if ((modifiers & Qt::ControlModifier) && sample.buttons == kRight &&
                   !navigationClaims(kRight, modifiers)) {
            adjust = Adjust::Strength; // §8 Ctrl+RMB drag
        }
        if (adjust != Adjust::None) {
            m_armed = Adjust::None;
            m_adjusting = adjust;
            m_adjustStartX = sample.position.x;
            m_adjustStartValue = adjust == Adjust::Size ? activePreset().size : activePreset().strength;
            return;
        }
        if (!tip || sample.kind == input::PointerKind::Eraser || navigationClaims(kLeft, modifiers)) {
            return; // navigation, or not a sculpting button
        }
        if (m_symmetry != nullptr && m_symmetry->pickAt(QPointF(sample.position.x, sample.position.y))) {
            return; // "Pick Centre Edge" took the click
        }
        beginStroke(sample, modifiers);
        return;
    }
    case input::PointerPhase::Move:
        if (m_adjusting != Adjust::None) {
            adjustTo(sample.position.x);
        } else if (m_pressed) {
            if (modifiers & Qt::AltModifier) {
                endStroke(); // §2: Alt mid-stroke ends the stroke
            } else {
                enqueue(sample);
            }
        }
        return;
    case input::PointerPhase::Release:
        if (m_adjusting != Adjust::None) {
            adjustTo(sample.position.x);
            m_adjusting = Adjust::None;
        } else if (m_pressed) {
            enqueue(sample);
            endStroke();
        }
        return;
    case input::PointerPhase::Hover:
        // A move with no button down while a stroke or an adjustment is open: the release
        // was lost (the pen left the tablet's range, a driver hiccup). End it here, or
        // undo, save and the level commands stay refused (audit 2026-11-25 M1).
        if (m_adjusting != Adjust::None) {
            m_adjusting = Adjust::None;
        } else if (m_pressed) {
            endStroke();
        }
        return;
    }
}

std::optional<std::size_t> StrokeController::objectUnder(QPointF pixel) const {
    const Scene* scene = m_viewport->scene();
    const std::unique_lock<std::timed_mutex> meshes = m_viewport->tryLockMeshes();
    if (scene == nullptr || !meshes.owns_lock()) {
        return std::nullopt;
    }
    const QSize size = m_viewport->size();
    const Ray ray = rayThroughPixel(m_viewport->camera(), Vec2{float(pixel.x()), float(pixel.y())},
                                    Vec2{float(size.width()), float(size.height())});
    std::optional<std::size_t> nearest;
    float distance = 0.0f;
    for (std::size_t i = 0; i < scene->objects.size(); ++i) {
        if (!scene->objects[i].visible) {
            continue;
        }
        const std::optional<RayHit> hit = scene->objects[i].mesh.raycast(ray);
        if (hit && (!nearest || hit->distance < distance)) {
            nearest = i;
            distance = hit->distance;
        }
    }
    return nearest;
}

void StrokeController::beginStroke(const input::PointerSample& sample, Qt::KeyboardModifiers modifiers) {
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!scene || scene->objects.empty() || !m_worker) {
        return;
    }
    if (m_levels->busy()) {
        emit message(tr("Cumadh is still working on the last command; the stroke was not applied."));
        return;
    }
    std::optional<std::size_t> object = objectUnder(QPointF(sample.position.x, sample.position.y));
    if (!object) {
        object = m_levels->targetObject();
        if (!object || !scene->objects[*object].visible) {
            return;
        }
    }

    if (m_guides != nullptr && m_guides->drawMode()) { // guide curves (ADR-026): Ctrl erases
        if (beginGuideStroke(*object, (modifiers & Qt::ControlModifier) != 0)) {
            enqueue(sample);
            emit strokeStateChanged();
        }
        return;
    }
    if (m_paint != nullptr && m_paint->paintMode()) {
        sculpt::StrokeSettings paintAlphas; // the stamp and stencil a paint stroke takes too (§5)
        paintAlphas.preset = activePreset();
        if (m_stamps != nullptr && paintAlphas.preset.stamp.enabled) {
            paintAlphas.stampImage = m_stamps->image(QString::fromStdString(paintAlphas.preset.stamp.image));
        }
        if (m_stencil != nullptr) {
            paintAlphas.stencil = m_stencil->strokeStencil();
        }
        if (beginPaintStroke(*object, paintAlphas)) {
            enqueue(sample);
            emit strokeStateChanged();
        }
        return;
    }
    // §3 Smooth on Shift: the Smooth brush at the current brush's size. The Freeze brush
    // keeps painting the mask: Shift smooths it, Ctrl erases, Ctrl+Shift inverts (§3
    // Freeze row; freeze_stroke.h).
    const bool shift = (modifiers & Qt::ShiftModifier) != 0;
    const bool freeze = m_brush == sculpt::BrushKind::Freeze;
    sculpt::StrokeSettings settings;
    settings.brush = shift && !freeze ? sculpt::BrushKind::Smooth : m_brush;
    settings.preset = preset(settings.brush);
    if (shift && !freeze) {
        settings.preset.size = activePreset().size;
    }
    settings.smooth = shift && freeze;
    settings.invert = (modifiers & Qt::ControlModifier) != 0; // §3 Invert (Ctrl)
    if (m_layers != nullptr && !freeze) { // §7: the object's current sculpt layer at its level
        QString refusal;
        const std::optional<uint32_t> layer = m_layers->strokeLayer(*object, &refusal);
        if (!layer) {
            emit message(refusal);
            return;
        }
        settings.layer = *layer;
    }
    if (m_symmetry != nullptr) {
        settings.symmetry = m_symmetry->strokeSymmetry(*object, scene->objects[*object].mesh); // §3 Mirror
    }
    if (m_stamps != nullptr && settings.preset.stamp.enabled) { // §5: the brush's stamp image
        settings.stampImage = m_stamps->image(QString::fromStdString(settings.preset.stamp.image));
    }
    if (m_stencil != nullptr) { // §5: the stencil modulates every brush
        settings.stencil = m_stencil->strokeStencil();
    }
    m_strokeBrush = settings.brush;
    m_strokeLabel = std::string(sculpt::brushId(m_strokeBrush));
    // The worker shares ownership of the scene (through the mesh) and of the lock
    // (ADR-011), so neither can be freed under it.
    m_worker->beginStroke(m_viewport->sharedMesh(*object), *object, settings, m_viewport->camera(),
                          m_viewport->sharedMeshLock());
    m_pressed = true;
    ++m_inFlight;
    enqueue(sample);
    emit strokeStateChanged();
}

bool StrokeController::beginPaintStroke(std::size_t object, const sculpt::StrokeSettings& sculptSettings) {
    QString refusal;
    std::unique_ptr<sculpt::WorkerStroke> stroke = m_paint->makeStroke(
        object, m_viewport->camera(), sculptSettings.stampImage, sculptSettings.stencil, &refusal);
    if (!stroke) {
        emit message(refusal);
        return false;
    }
    m_strokeLabel = std::string(paint::paintBrushId(m_paint->brush())); // names its undo entry
    m_worker->beginStroke(std::move(stroke), m_viewport->sharedMesh(object), object,
                          m_viewport->sharedMeshLock());
    m_pressed = true;
    ++m_inFlight;
    return true;
}

bool StrokeController::beginGuideStroke(std::size_t object, bool erase) {
    QString refusal;
    std::unique_ptr<sculpt::WorkerStroke> stroke =
        m_guides->makeStroke(object, m_viewport->camera(), activePreset().size, erase, &refusal);
    if (!stroke) {
        emit message(refusal);
        return false;
    }
    m_strokeLabel = erase ? kEraseGuideCurvesLabel : kDrawGuideCurveLabel; // names its undo entry
    m_worker->beginStroke(std::move(stroke), m_viewport->sharedMesh(object), object,
                          m_viewport->sharedMeshLock());
    m_pressed = true;
    ++m_inFlight;
    return true;
}

void StrokeController::enqueue(const input::PointerSample& sample) {
    if (!m_worker) {
        return;
    }
    const QSize size = m_viewport->size();
    m_worker->addSample(
        sculpt::StrokeSample{sample, Vec2{float(size.width()), float(size.height())}, sculpt::steadyNowNs()});
}

void StrokeController::endStroke() {
    if (!m_pressed || !m_worker) {
        return;
    }
    m_pressed = false;
    m_worker->endStroke(m_strokeLabel);
}

void StrokeController::onStrokeFinished(sculpt::StrokeOutcome& outcome) {
    if (outcome.job) { // a job on the worker threw (M4 review B1): nothing to record
        //: %1 the error's own (English) description
        emit message(tr("An update on the stroke worker failed: %1")
                         .arg(QString::fromStdString(outcome.failure.describe())));
        return;
    }
    --m_inFlight;
    ++m_totals.strokes;
    m_totals.batches += outcome.batches;
    m_totals.dabs += outcome.stats.dabs;
    m_totals.hits += outcome.stats.hits;
    m_totals.dabMs += outcome.dabMs;
    m_totals.patchMs += outcome.patchMs;
    m_totals.verticesMoved += outcome.stats.verticesMoved;
    m_totals.patchedVertices += outcome.patchedVertices;
    m_totals.findMs += outcome.stats.findMs;
    m_totals.brushMs += outcome.stats.brushMs;
    m_totals.writeMs += outcome.stats.writeMs;
    m_totals.lockWaitMs += outcome.lockWaitMs;
    m_totals.samplesMs += outcome.samplesMs;
    m_totals.finishMs += outcome.finishMs;
    if (outcome.failure.kind == ThreadFailure::Kind::OutOfMemory) {
        emit message(tr("The stroke stopped early: there was not enough memory. What it did can be undone."));
    } else if (outcome.failure.failed()) {
        //: %1 the error's own (English) description
        emit message(tr("The stroke stopped early (%1). What it did can be undone.")
                         .arg(QString::fromStdString(outcome.failure.describe())));
    } else if (!outcome.started) {
        emit message(tr("The stroke was not applied: the level is not ready yet."));
    }
    if (!outcome.stats.symmetryProblem.empty() && m_symmetry != nullptr) {
        emit message(m_symmetry->unmirroredStrokeMessage()); // in the words of the mode chosen
    }
    // The scene cannot be replaced while a stroke is in progress (MainWindow::
    // sceneChangeRefused), but a record must never reach the history of another scene:
    // its delta points into the mesh it edited.
    if (outcome.delta && outcome.mesh == m_viewport->sharedMesh(outcome.object)) {
        m_levels->recordStroke(std::move(outcome.delta));
    }
    emit strokeStateChanged();
}

void StrokeController::adjustTo(float x) {
    const float dx = x - m_adjustStartX;
    if (m_adjusting == Adjust::Size) {
        setSize(m_adjustStartValue + dx);
        emit message(tr("Brush size: %1 px").arg(QLocale().toString(activePreset().size, 'f', 0)));
    } else if (m_adjusting == Adjust::Strength) {
        setStrength(m_adjustStartValue + dx * kStrengthPerPixel);
        emit message(tr("Brush strength: %1").arg(QLocale().toString(activePreset().strength, 'f', 0)));
    }
}

} // namespace cumadh::app
