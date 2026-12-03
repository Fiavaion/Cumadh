#include "app/smoke_remesh.h"

#include "app/alpha_shelf.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/remesh_controller.h"
#include "app/remesh_dialog.h"
#include "app/stroke_controller.h"
#include "app/uv_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "paint/channel_stack.h"
#include "paint/texture_format.h"
#include "remesh/remesh.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QLocale>
#include <QSpinBox>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

// Qt's own input entry point for synthetic mouse events (LESSON-TEST-002).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kTimeoutMs = 300'000;
constexpr int kStarterTimeoutMs = 1'800'000;
constexpr double kChangedAtLeast = 0.005; // 0.5 % of pixels differ: "the picture changed"
constexpr double kSameAtMost = 0.001;     // at most 0.1 % differ: "the same picture"
constexpr std::size_t kLevel = 2;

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

// The Remesh dialog's memory estimate and target cap (TD-063), on a made-up object whose
// budget holds only part of the box's range: the box stops at the largest target the core
// accepts, a larger one typed in is clamped, and the estimate follows the target live.
QString checkRemeshEstimate(QWidget* parent) {
    RemeshObject object;
    object.name = QStringLiteral("Estimate");
    object.levelTriangles = {2'000'000};
    object.levelSourceBytes = {64u << 20};
    object.heldBytes = 512u << 20;
    const uint64_t budget = uint64_t{4} << 30;
    const uint32_t expected = remesh::largestRemeshTarget(
        object.levelTriangles[0], budget - object.heldBytes - object.levelSourceBytes[0],
        remesh::RemeshOptions{}, 2'000'000);
    RemeshDialog capped({object}, 0, budget, parent);
    auto* faces = capped.findChild<QSpinBox*>(QStringLiteral("remesh.faces"));
    auto* estimate = capped.findChild<QLabel*>(QStringLiteral("remesh.estimate"));
    if (faces == nullptr || estimate == nullptr) {
        return QStringLiteral("no target box or estimate in the Remesh dialog");
    }
    if (expected < 1000 || expected >= 2'000'000 || faces->maximum() != static_cast<int>(expected)) {
        return QStringLiteral("target capped at %1, expected %2").arg(faces->maximum()).arg(expected);
    }
    faces->setValue(2'000'000);
    if (faces->value() != static_cast<int>(expected) ||
        !estimate->text().contains(QLocale().toString(expected))) {
        return QStringLiteral("a target over the cap was not clamped (%1), or the cap is not said: %2")
            .arg(faces->value())
            .arg(estimate->text());
    }
    const QString atCap = estimate->text();
    faces->setValue(1000);
    if (estimate->text() == atCap || estimate->text().isEmpty() ||
        !faces->accessibleDescription().contains(estimate->text())) {
        return QStringLiteral("the estimate did not follow the target: %1").arg(estimate->text());
    }
    RemeshDialog unbudgeted({object}, 0, 0, parent);
    if (auto* box = unbudgeted.findChild<QSpinBox*>(QStringLiteral("remesh.faces"));
        box->maximum() != 2'000'000) {
        return QStringLiteral("without a budget the target is capped at %1").arg(box->maximum());
    }
    return QString();
}
// How much of the frame differs by more than a shading difference (24 levels): a bump
// lost or moved shows, the new mesh's slightly different smooth normals do not.
double differsClearly(const std::vector<render::Rgb8>& a, const std::vector<render::Rgb8>& b) {
    if (a.size() != b.size() || a.empty()) {
        return 1.0;
    }
    std::size_t changed = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const int d =
            std::max({std::abs(a[i].r - b[i].r), std::abs(a[i].g - b[i].g), std::abs(a[i].b - b[i].b)});
        changed += d > 24 ? 1 : 0;
    }
    return static_cast<double>(changed) / static_cast<double>(a.size());
}

} // namespace

RemeshSmokeTest::RemeshSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step %1").arg(m_step));
    });
    m_poll.setInterval(20);
    connect(&m_poll, &QTimer::timeout, this, &RemeshSmokeTest::poll);
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &RemeshSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
    connect(m_window->remesh(), &RemeshController::finished, this, [this](bool ok, const QString& message) {
        m_remeshDone = true;
        m_remeshOk = ok;
        m_remeshMessage = message;
    });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
    buildSteps();
}

void RemeshSmokeTest::start() {
    // The starter remeshes (--smoke-output) take about a minute in a release build, many in a
    // debug one.
    m_watchdog.start(m_outputDirectory.isEmpty() ? kTimeoutMs : kStarterTimeoutMs);
    m_window->viewport()->requestUpdate();
}

// A 384-quad sphere with UVs (a spherical projection, all in tile 1001, for paint) and two
// levels (6 144 quads at level 2), shown at level 2.
bool RemeshSmokeTest::load() {
    Mesh sphere = makeQuadSphere(8);
    for (const uint32_t v : sphere.corners) {
        const Vec3 p = normalize(sphere.positions[v]);
        sphere.uvs.push_back({0.5f + std::atan2(p.z, p.x) / 6.2831853f, 0.5f + std::asin(p.y) / 3.1415927f});
    }
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"sphere", MultiresMesh(std::move(sphere)), true});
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
    return true;
}

QString RemeshSmokeTest::idle() const {
    return m_window->levels()->busy() || m_window->remesh()->busy() || m_window->uv()->busy() ||
                   m_window->strokes()->strokeInProgress() || m_window->lighting()->environmentBusy() ||
                   m_window->viewport()->scene() == nullptr
               ? QStringLiteral("wait")
               : QString();
}

void RemeshSmokeTest::buildSteps() {
    LevelController* levels = m_window->levels();
    const auto mesh = [this]() -> const MultiresMesh& {
        return m_window->viewport()->scene()->objects.front().mesh;
    };
    const auto topCommand = [levels]() -> std::string {
        const UndoStack& history = levels->history();
        return history.index() == 0 ? std::string() : history.command(history.index() - 1).label();
    };
    const auto setWireframe = [this](bool on) {
        render::DisplayOptions options = m_window->viewport()->displayOptions();
        options.wireframe = on;
        m_window->viewport()->setDisplayOptions(options);
    };
    // Steps the shown level towards `target`, one level a poll; "wait" until there.
    const auto stepTo = [this, levels, mesh](std::size_t target) {
        if (const QString busy = idle(); !busy.isEmpty()) {
            return busy;
        }
        if (mesh().activeLevel() > target) {
            levels->stepDown();
            return QStringLiteral("wait");
        }
        if (mesh().activeLevel() < target) {
            levels->stepUp();
            return QStringLiteral("wait");
        }
        return QString();
    };

    // Mesh > Remesh's dialog: every field has a label it is the buddy of, every check box a
    // text and a description; saved as an image with --smoke-output; then cancelled.
    m_steps.push_back(
        {QStringLiteral("dialog"), [this] { m_window->remesh()->showDialog(); },
         [this] {
             auto* dialog = m_window->findChild<RemeshDialog*>(QStringLiteral("dialog.remesh"));
             if (dialog == nullptr || !dialog->isVisible()) {
                 return QStringLiteral("wait");
             }
             QStringList problems;
             const QList<QLabel*> labels = dialog->findChildren<QLabel*>();
             const auto labelled = [&labels](const QWidget* field) {
                 return std::any_of(labels.begin(), labels.end(),
                                    [field](const QLabel* label) { return label->buddy() == field; });
             };
             for (const QWidget* field : dialog->findChildren<QSpinBox*>()) {
                 if (!labelled(field)) {
                     problems << field->objectName();
                 }
             }
             for (const QWidget* field : dialog->findChildren<QComboBox*>()) {
                 if (!labelled(field)) {
                     problems << field->objectName();
                 }
             }
             for (const QCheckBox* box : dialog->findChildren<QCheckBox*>()) {
                 if (box->text().isEmpty() || box->accessibleDescription().isEmpty()) {
                     problems << box->objectName();
                 }
             }
             // The real object's estimate is shown (the levels' budget is set in every run).
             const auto* estimate = dialog->findChild<QLabel*>(QStringLiteral("remesh.estimate"));
             if (estimate == nullptr || estimate->isHidden() || estimate->text().isEmpty()) {
                 problems << QStringLiteral("remesh.estimate (empty)");
             }
             if (!m_outputDirectory.isEmpty()) {
                 dialog->grab().save(QDir(m_outputDirectory).filePath(QStringLiteral("remesh_dialog.png")));
             }
             dialog->reject();
             if (const QString estimateProblem = checkRemeshEstimate(m_window); !estimateProblem.isEmpty()) {
                 problems << estimateProblem;
             }
             return problems.isEmpty() ? QString()
                                       : QStringLiteral("unlabelled controls or a wrong estimate: %1")
                                             .arg(problems.join(QStringLiteral(", ")));
         },
         Picture::Any});
    // A Diffuse paint channel, which the remesh takes off and Undo gives back.
    PaintController* paint = m_window->paint();
    m_steps.push_back(
        {QStringLiteral("paint"),
         [this, paint] {
             QString error;
             paint->setChannel(paint::PaintChannel::Diffuse);
             if (!paint->setupChannel(1024, paint::defaultFormat(paint::PaintChannel::Diffuse), &error)) {
                 m_log << error;
             }
         },
         [this, paint] {
             if (const QString busy = idle(); !busy.isEmpty()) {
                 return busy;
             }
             return paint->document(0) != nullptr ? QString()
                                                  : QStringLiteral("the paint channel was not set up: %1")
                                                        .arg(m_log.join(QStringLiteral(", ")));
         },
         Picture::Any});
    // A bump facing the camera at level 2, as a stroke would make it (on the history).
    m_steps.push_back({QStringLiteral("bump"),
                       [this, levels] {
                           const Camera& camera = m_window->viewport()->camera();
                           const Vec3 centre = normalize(normalize(camera.eye()) + camera.right() * 0.3f);
                           levels->editActiveLevel([centre](const MultiresMesh& m, std::size_t level) {
                               const Mesh& shown = m.level(level);
                               const std::vector<TangentFrame>& frames = m.levelData(level).frames;
                               LevelController::ScriptedEdit bump;
                               for (uint32_t v = 0; v < shown.positions.size(); ++v) {
                                   const float s = length(shown.positions[v] - centre) / 0.5f;
                                   if (s < 1.0f) {
                                       bump.vertices.push_back(v);
                                       bump.positions.push_back(shown.positions[v] +
                                                                frames[v].normal * (0.2f * (1 - s * s)));
                                   }
                               }
                               return bump;
                           });
                       },
                       [this, mesh] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           m_oldPositions = mesh().active().positions;
                           return QString();
                       },
                       Picture::Any, QStringLiteral("before")});
    m_steps.push_back({QStringLiteral("remesh"),
                       [this] {
                           RemeshRequest request;
                           request.object = 0;
                           request.options.targetFaces = 800;
                           request.options.levels = 2;
                           m_window->remesh()->run(request, false);
                       },
                       [this, mesh, topCommand] {
                           if (!m_remeshDone || !idle().isEmpty()) {
                               return QStringLiteral("wait");
                           }
                           if (!m_remeshOk) {
                               return QStringLiteral("the remesh failed: %1").arg(m_remeshMessage);
                           }
                           m_log << m_remeshMessage;
                           const MultiresMesh& m = mesh();
                           std::size_t quads = 0;
                           for (const Face& face : m.base().faces) {
                               quads += face.cornerCount == 4 ? 1 : 0;
                           }
                           if (topCommand() != "Remesh") {
                               return QStringLiteral("'Remesh' is not on the history");
                           }
                           if (m.levelCount() != 3 || m.activeLevel() != 2) {
                               return QStringLiteral("the new mesh has %1 levels, level %2 shown")
                                   .arg(m.levelCount())
                                   .arg(m.activeLevel());
                           }
                           if (m_window->paint()->document(0) != nullptr) {
                               return QStringLiteral("the paint is still on the remeshed model");
                           }
                           if (quads * 100 < m.base().faceCount() * 98 || m.base().faceCount() < 400) {
                               return QStringLiteral("the new base has %1 quads of %2 faces")
                                   .arg(quads)
                                   .arg(m.base().faceCount());
                           }
                           return QString();
                       },
                       Picture::Any, QStringLiteral("remeshed"), QString(), QStringLiteral("before"), 0.02});
    // The new base with its wireframe: the frame to look at.
    m_steps.push_back({QStringLiteral("base-wireframe"), [setWireframe] { setWireframe(true); },
                       [stepTo] { return stepTo(0); }, Picture::Changes, QStringLiteral("remeshed-base")});
    m_steps.push_back({QStringLiteral("level-2"), [setWireframe] { setWireframe(false); },
                       [stepTo] { return stepTo(kLevel); }, Picture::Changes, QString(),
                       QStringLiteral("remeshed")});
    m_steps.push_back({QStringLiteral("undo"), [levels] { levels->undo(); },
                       [this, mesh, topCommand] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           const Mesh& shown = mesh().active();
                           if (topCommand() == "Remesh" || mesh().base().faceCount() != 384 ||
                               shown.positions.size() != m_oldPositions.size() ||
                               std::memcmp(shown.positions.data(), m_oldPositions.data(),
                                           m_oldPositions.size() * sizeof(Vec3)) != 0) {
                               return QStringLiteral("Undo did not give back the old mesh");
                           }
                           return m_window->paint()->document(0) != nullptr
                                      ? QString()
                                      : QStringLiteral("Undo did not give back the paint");
                       },
                       Picture::Any, QString(), QStringLiteral("before")});
    m_steps.push_back({QStringLiteral("redo"), [levels] { levels->redo(); },
                       [this, mesh, topCommand] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return topCommand() == "Remesh" && mesh().base().faceCount() != 384 &&
                                          m_window->paint()->document(0) == nullptr
                                      ? QString()
                                      : QStringLiteral("Redo did not put the new mesh back, without paint");
                       },
                       Picture::Any, QString(), QStringLiteral("remeshed")});
    buildUvPaintSteps();
    if (!m_outputDirectory.isEmpty()) {
        buildStarterSteps();
    }
}

// Remesh, then Auto UV, then paint (ADR-024, ADR-025): the remeshed model has no UVs and no
// paint; Mesh > UV > Auto UV gives it UVs, a new Diffuse channel takes a red dab, and Undo
// goes back through all three, each step's mesh and paint checked, the dab's frames compared.
void RemeshSmokeTest::buildUvPaintSteps() {
    LevelController* levels = m_window->levels();
    PaintController* paint = m_window->paint();
    const auto mesh = [this]() -> const MultiresMesh& {
        return m_window->viewport()->scene()->objects.front().mesh;
    };
    const auto topCommand = [levels]() -> std::string {
        const UndoStack& history = levels->history();
        return history.index() == 0 ? std::string() : history.command(history.index() - 1).label();
    };
    // QA 2026-10: the refusal said only that the object has no UVs; it names the way out.
    m_steps.push_back(
        {QStringLiteral("paint-refused-without-uvs"), [] {},
         [paint] {
             QString error;
             if (paint->setupChannel(1024, paint::defaultFormat(paint::PaintChannel::Diffuse), &error)) {
                 return QStringLiteral("a channel was set up on the remeshed model without UVs");
             }
             return error.contains(QStringLiteral("Mesh > UV > Auto UV"))
                        ? QString()
                        : QStringLiteral("the no-UVs refusal does not name Auto UV: %1").arg(error);
         },
         Picture::Any});
    m_steps.push_back({QStringLiteral("auto-uv"),
                       [this] {
                           m_window->uv()->setConfirmation([](const QString&) { return true; });
                           uv::UnwrapOptions options;
                           options.resolution = 1024;
                           m_window->uv()->autoUnwrap(options);
                       },
                       [this, mesh, topCommand] {
                           if (const QString busy = idle(); !busy.isEmpty() || m_window->uv()->busy()) {
                               return QStringLiteral("wait");
                           }
                           if (topCommand() != "Auto UV") {
                               return QStringLiteral("'Auto UV' is not on the history after the remesh");
                           }
                           return mesh().base().uvs.size() == mesh().base().corners.size()
                                      ? QString()
                                      : QStringLiteral("the remeshed base has no UVs");
                       },
                       Picture::Any});
    m_steps.push_back(
        {QStringLiteral("new-channel"),
         [this, paint] {
             if (QAction* mode = m_window->findChild<QAction*>(QStringLiteral("paint.mode"))) {
                 mode->trigger();
             }
             QString error;
             paint->setChannel(paint::PaintChannel::Diffuse);
             if (!paint->setupChannel(1024, paint::defaultFormat(paint::PaintChannel::Diffuse), &error)) {
                 m_log << error;
             }
             paint->setColour({1.0f, 0.0f, 0.0f});
             paint->setBrush(paint::PaintBrushKind::Paint);
             paint->setSize(60.0f);
         },
         [this, paint] {
             if (paint->stack() == nullptr) {
                 return QStringLiteral("no paint channel on the remeshed model: %1")
                     .arg(m_log.join(QStringLiteral(", ")));
             }
             return idle();
         },
         Picture::Any, QStringLiteral("unpainted")});
    m_steps.push_back({QStringLiteral("dab"),
                       [this] {
                           VulkanViewport* viewport = m_window->viewport();
                           const QPointF centre(viewport->width() * 0.5, viewport->height() * 0.5);
                           dab(centre, centre + QPointF(viewport->width() * 0.05, 0.0));
                       },
                       [this, paint] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           const paint::ChannelStack* stack = paint->stack();
                           if (stack == nullptr || stack->composite().keys().empty()) {
                               return QStringLiteral("the dab left no paint in the new UVs");
                           }
                           return paint->fallbacks() == 0 ? QString()
                                                          : QStringLiteral("the dab fell back to the CPU");
                       },
                       Picture::Changes, QStringLiteral("painted")});
    m_steps.push_back({QStringLiteral("undo-dab"), [levels] { levels->undo(); },
                       [this, topCommand] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return topCommand() == "Auto UV" ? QString()
                                                            : QStringLiteral("Undo did not take the dab off");
                       },
                       Picture::Changes, QString(), QStringLiteral("unpainted")});
    m_steps.push_back({QStringLiteral("undo-auto-uv"), [levels] { levels->undo(); },
                       [this, mesh, topCommand] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           return topCommand() == "Remesh" && mesh().base().uvs.empty()
                                      ? QString()
                                      : QStringLiteral("Undo did not take the new UVs off");
                       },
                       Picture::Any});
    m_steps.push_back({QStringLiteral("undo-remesh"), [levels] { levels->undo(); },
                       [this, mesh, topCommand] {
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           const Mesh& shown = mesh().active();
                           if (topCommand() == "Remesh" || mesh().base().faceCount() != 384 ||
                               shown.positions.size() != m_oldPositions.size() ||
                               std::memcmp(shown.positions.data(), m_oldPositions.data(),
                                           m_oldPositions.size() * sizeof(Vec3)) != 0) {
                               return QStringLiteral("Undo did not give back the old mesh");
                           }
                           const paint::PaintDocument* document = m_window->paint()->document(0);
                           return document != nullptr && document != m_newDocument
                                      ? QString()
                                      : QStringLiteral("Undo did not give back the old mesh's paint");
                       },
                       Picture::Any});
}

// With --smoke-output only: the Head and Skull starters remeshed at the dialog's defaults
// (adaptive density on, 20 000 quads; remesh rework R6), each at the quality tool's levels
// (cumadh_remesh_quality's "head" and "skull" cases: 3 and 2 levels added), then close-ups of
// the places that broke (the Head's ear, eye and mouth, the Skull's nose and mouth and right eye;
// the quality tool's own close-ups, orthographic), shaded at the top level and wireframed at the
// base, for a person to look at. Checked only that each remesh succeeds; the pictures are not
// compared with anything.
void RemeshSmokeTest::buildStarterSteps() {
    LevelController* levels = m_window->levels();
    const auto mesh = [this]() -> const MultiresMesh& {
        return m_window->viewport()->scene()->objects.front().mesh;
    };
    const auto setWireframe = [this](bool on) {
        render::DisplayOptions options = m_window->viewport()->displayOptions();
        options.wireframe = on;
        m_window->viewport()->setDisplayOptions(options);
    };
    struct CloseUp {
        const char* name;
        Vec3 centre;
        float halfHeight; // world units, from the centre to the frame's top
        float yawDegrees; // 0: from the front (+Z), 90: from the right (+X)
    };
    struct Starter {
        const char* name;
        std::size_t levels;
        std::vector<CloseUp> closeUps;
    };
    const std::vector<Starter> starters = {
        {"Head",
         3,
         {{"ear", {0.08f, 0.746f, 0.042f}, 0.03f, 90.0f},
          {"eye", {0.033f, 0.767f, 0.13f}, 0.022f, 0.0f},
          {"mouth", {0.0f, 0.69f, 0.15f}, 0.035f, 0.0f}}},
        {"Skull",
         2,
         {{"nosemouth", {0.0f, 0.295f, 0.0f}, 0.045f, 0.0f},
          {"righteye", {-0.0244f, 0.342f, 0.0f}, 0.025f, 0.0f}}},
    };
    const auto look = [this](const CloseUp& c) {
        Camera& camera = m_window->viewport()->camera();
        camera.projection = ProjectionMode::Orthographic;
        camera.yaw = c.yawDegrees * 3.1415927f / 180.0f;
        camera.pitch = 0.0f;
        camera.focus = camera.pivot = c.centre;
        camera.distance = c.halfHeight / std::tan(0.5f * camera.fieldOfViewY);
        camera.farClip = 10.0f; // the depth range is centred on the eye: the whole model shows
        m_window->viewport()->requestUpdate();
    };
    for (const Starter& starter : starters) {
        const QString name = QString::fromLatin1(starter.name).toLower();
        const std::size_t wanted = starter.levels;
        m_steps.push_back(
            {QStringLiteral("%1-open").arg(name),
             [this, setWireframe, file = QString::fromLatin1(starter.name)] {
                 QString error;
                 const QString path =
                     QDir(defaultAssetsDirectory()).filePath(QStringLiteral("starters/%1.obj").arg(file));
                 if (!m_window->importMeshFile(path, &error)) {
                     m_log << error;
                 }
                 setWireframe(false);
             },
             [this, levels, mesh, wanted] {
                 if (const QString busy = idle(); !busy.isEmpty()) {
                     return busy;
                 }
                 if (mesh().levelCount() < wanted + 1) {
                     levels->addLevel();
                     return QStringLiteral("wait");
                 }
                 return QString();
             },
             Picture::Any});
        m_steps.push_back({QStringLiteral("%1-remesh").arg(name),
                           [this] {
                               m_remeshDone = false;
                               RemeshRequest request;
                               request.object = 0; // the dialog's defaults otherwise
                               m_window->remesh()->run(request, false);
                           },
                           [this] {
                               if (!m_remeshDone || !idle().isEmpty()) {
                                   return QStringLiteral("wait");
                               }
                               m_log << m_remeshMessage;
                               return m_remeshOk
                                          ? QString()
                                          : QStringLiteral("the remesh failed: %1").arg(m_remeshMessage);
                           },
                           Picture::Any});
        for (const bool base : {false, true}) {
            for (std::size_t k = 0; k < starter.closeUps.size(); ++k) {
                const CloseUp c = starter.closeUps[k];
                const QString stage = base ? QStringLiteral("basewire") : QStringLiteral("top");
                const bool first = k == 0;
                m_steps.push_back({QStringLiteral("%1-%2-%3").arg(name, stage, QString::fromLatin1(c.name)),
                                   [look, c, setWireframe, base, first] {
                                       if (first) {
                                           setWireframe(base);
                                       }
                                       look(c);
                                   },
                                   [this, levels, mesh, base] {
                                       if (const QString busy = idle(); !busy.isEmpty()) {
                                           return busy;
                                       }
                                       const std::size_t target = base ? 0 : mesh().highestLevel();
                                       if (mesh().activeLevel() > target) {
                                           levels->stepDown();
                                           return QStringLiteral("wait");
                                       }
                                       if (mesh().activeLevel() < target) {
                                           levels->stepUp();
                                           return QStringLiteral("wait");
                                       }
                                       return QString();
                                   },
                                   Picture::Any,
                                   QStringLiteral("%1_%2_%3").arg(name, stage, QString::fromLatin1(c.name))});
            }
        }
    }
}

void RemeshSmokeTest::dab(QPointF from, QPointF to) {
    VulkanViewport* viewport = m_window->viewport();
    m_newDocument = m_window->paint()->document(0);
    constexpr int kSamples = 8;
    for (int i = 0; i < kSamples; ++i) {
        const QPointF at = from + (to - from) * (static_cast<double>(i) / (kSamples - 1));
        const bool first = i == 0;
        const bool last = i == kSamples - 1;
        const QEvent::Type type = first  ? QEvent::MouseButtonPress
                                  : last ? QEvent::MouseButtonRelease
                                         : QEvent::MouseMove;
        qt_handleMouseEvent(viewport, at, viewport->mapToGlobal(at), last ? Qt::NoButton : Qt::LeftButton,
                            first || last ? Qt::LeftButton : Qt::NoButton, type, Qt::NoModifier, m_timestamp);
        m_timestamp += 5;
    }
    viewport->hideBrushCursor(); // the ring would differ between frames compared pixel for pixel
}

void RemeshSmokeTest::onFramePresented() {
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
        QTimer::singleShot(0, this, &RemeshSmokeTest::runStep);
        return;
    }
    if (m_captureRequested && m_window->viewport()->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &RemeshSmokeTest::captureDone);
    }
}

void RemeshSmokeTest::runStep() {
    m_steps[m_step].act();
    m_poll.start();
}

void RemeshSmokeTest::poll() {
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

void RemeshSmokeTest::captureDone() {
    const Step& step = m_steps[m_step];
    const ReadbackImage image = m_window->viewport()->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }
    const auto saved = [this](const QString& name) -> const std::vector<render::Rgb8>* {
        const auto found = std::find_if(m_saved.begin(), m_saved.end(),
                                        [&name](const auto& entry) { return entry.first == name; });
        return found == m_saved.end() ? nullptr : &found->second;
    };
    const double changed = changedFraction(image.pixels, m_previous);
    m_log << QStringLiteral("%1 %2%").arg(step.name).arg(changed * 100.0, 0, 'f', 1);
    if (step.picture == Picture::Changes && changed < kChangedAtLeast) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': the picture did not change (%2 %)")
                                             .arg(step.name)
                                             .arg(changed * 100.0, 0, 'f', 2));
        return;
    }
    if (!step.sameAs.isEmpty()) {
        const std::vector<render::Rgb8>* frame = saved(step.sameAs);
        const double differs = frame == nullptr ? 1.0 : changedFraction(image.pixels, *frame);
        if (differs > kSameAtMost) {
            finish(SmokeResult::WrongColour,
                   QStringLiteral("FAIL, step '%1': %2 % differs from the frame '%3'")
                       .arg(step.name)
                       .arg(differs * 100.0, 0, 'f', 2)
                       .arg(step.sameAs));
            return;
        }
    }
    if (!step.like.isEmpty()) {
        const std::vector<render::Rgb8>* frame = saved(step.like);
        const double differs = frame == nullptr ? 1.0 : differsClearly(image.pixels, *frame);
        m_log << QStringLiteral("%1 differs clearly from '%2' in %3 % of the frame")
                     .arg(step.name, step.like)
                     .arg(differs * 100.0, 0, 'f', 2);
        if (differs > step.likeAtMost) {
            finish(SmokeResult::WrongColour, QStringLiteral("FAIL, step '%1': %2 % differs clearly from '%3'")
                                                 .arg(step.name)
                                                 .arg(differs * 100.0, 0, 'f', 2)
                                                 .arg(step.like));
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
                                     .filePath(QStringLiteral("remesh_%1_%2.png")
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
    finish(SmokeResult::Pass, QStringLiteral("PASS, %1 remesh steps: %2")
                                  .arg(m_steps.size())
                                  .arg(m_log.join(QStringLiteral(", "))));
}

void RemeshSmokeTest::finish(SmokeResult result, const QString& message) {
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
