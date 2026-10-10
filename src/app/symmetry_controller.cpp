#include "app/symmetry_controller.h"

#include "app/level_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/math/bounds.h"
#include "core/mesh/topological_mirror.h"
#include "core/multires/mirror_levels.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"
#include "core/scene/scene.h"

#include <QEvent>
#include <QKeyEvent>
#include <QLocale>

#include <algorithm>
#include <cmath>
#include <utility>

namespace cre::app {
namespace {

using Choice = SymmetryController::Choice;

sculpt::SymmetryAxis axisOf(Choice choice) {
    switch (choice) {
    case Choice::WorldY:
    case Choice::LocalY: return sculpt::SymmetryAxis::Y;
    case Choice::WorldZ:
    case Choice::LocalZ: return sculpt::SymmetryAxis::Z;
    default: return sculpt::SymmetryAxis::X;
    }
}

QString axisLetter(sculpt::SymmetryAxis axis) {
    switch (axis) {
    case sculpt::SymmetryAxis::X: return QStringLiteral("X");
    case sculpt::SymmetryAxis::Y: return QStringLiteral("Y");
    case sculpt::SymmetryAxis::Z: return QStringLiteral("Z");
    }
    return {};
}

// The squared distance from p to the segment ab.
float squaredDistanceToSegment(Vec3 p, Vec3 a, Vec3 b) {
    const Vec3 ab = b - a;
    const float lengthSquared = dot(ab, ab);
    const float t = lengthSquared > 0.0f ? std::clamp(dot(p - a, ab) / lengthSquared, 0.0f, 1.0f) : 0.0f;
    const Vec3 d = a + ab * t - p;
    return dot(d, d);
}

// The base face a face of `level` descends from (subdivision.h: level 1 has one quad
// per base corner, from the face's first corner; every later level four per quad).
uint32_t baseFaceOf(const MultiresMesh& mesh, std::size_t level, uint32_t face) {
    for (std::size_t k = level; k > 1; --k) {
        face /= 4;
    }
    if (level == 0) {
        return face;
    }
    const std::vector<Face>& faces = mesh.base().faces;
    const auto after = std::upper_bound(faces.begin(), faces.end(), face, [](uint32_t corner, const Face& f) {
        return corner < f.firstCorner;
    });
    return static_cast<uint32_t>(std::distance(faces.begin(), after) - 1);
}

} // namespace

SymmetryController::SymmetryController(VulkanViewport* viewport, LevelController* levels, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_levels(levels) {
    connect(m_viewport, &VulkanViewport::sceneChanged, this, [this] {
        m_objects.clear();
        m_pickArmed = false;
        describe();
    });
    // A new base (Delete Lower Levels) or another target object: check the mirror still
    // fits, and say what applies now.
    connect(m_levels, &LevelController::levelsChanged, this, [this] {
        const std::optional<std::size_t> object = m_levels->targetObject();
        const Scene* scene = m_viewport->scene();
        if (object && scene != nullptr && *object < m_objects.size() && m_objects[*object].topology) {
            const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
            if (lock.owns_lock() &&
                !m_objects[*object].topology->matches(scene->objects[*object].mesh.base())) {
                m_objects[*object] = {};
            }
        }
        describe();
    });
    m_viewport->installEventFilter(this);
    describe();
}

QString SymmetryController::choiceName(Choice choice) {
    switch (choice) {
    case Choice::Off: return tr("Off");
    case Choice::WorldX: return tr("X");
    case Choice::WorldY: return tr("Y");
    case Choice::WorldZ: return tr("Z");
    case Choice::LocalX: return tr("Local X");
    case Choice::LocalY: return tr("Local Y");
    case Choice::LocalZ: return tr("Local Z");
    case Choice::Tangent: return tr("Tangent");
    case Choice::Topological: return tr("Topological");
    }
    return {};
}

void SymmetryController::setChoice(Choice choice) {
    if (choice == m_choice) {
        return;
    }
    m_choice = choice;
    emit choiceChanged(choice);
    if (needsTopology(choice)) {
        // Find the mirror now, so the panel says at once whether it can work.
        const std::optional<std::size_t> object = m_levels->targetObject();
        if (object && !(*object < m_objects.size() && m_objects[*object].topology)) {
            findCentreEdge();
            return;
        }
    }
    describe();
}

SymmetryController::ObjectState& SymmetryController::state(std::size_t object) {
    if (object >= m_objects.size()) {
        m_objects.resize(object + 1);
    }
    return m_objects[object];
}

bool SymmetryController::detect(ObjectState& objectState, const MultiresMesh& mesh) {
    for (int axis = 0; axis < 3; ++axis) {
        MirrorResult result = detectCentreEdge(mesh.base(), axis);
        if (result.ok()) {
            objectState.topology = std::make_shared<LevelMirrors>(mesh.base(), std::move(result.map));
            return true;
        }
    }
    objectState.topology.reset();
    return false;
}

bool SymmetryController::findCentreEdge() {
    const std::optional<std::size_t> object = m_levels->targetObject();
    const Scene* scene = m_viewport->scene();
    if (!object || scene == nullptr) {
        emit message(tr("There is no object to find a centre line on."));
        return false;
    }
    const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
    if (!lock.owns_lock()) {
        emit message(tr("Cré is still sculpting; find the centre edge again in a moment."));
        return false;
    }
    ObjectState& objectState = state(*object);
    objectState.localCentre.reset(); // Local mirrors re-take the centre too
    const bool found = detect(objectState, scene->objects[*object].mesh);
    describe();
    emit message(m_details);
    return found;
}

void SymmetryController::armPick() {
    m_pickArmed = true;
    emit message(tr("Click near an edge on the object's centre line to pick it (Esc cancels)."));
}

bool SymmetryController::pickAt(QPointF pixel) {
    if (!m_pickArmed) {
        return false;
    }
    m_pickArmed = false;
    const Scene* scene = m_viewport->scene();
    const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
    if (scene == nullptr || !lock.owns_lock()) {
        emit message(tr("Cré is still sculpting; pick the centre edge again in a moment."));
        return true;
    }
    const QSize size = m_viewport->size();
    const Ray ray = rayThroughPixel(m_viewport->camera(), Vec2{float(pixel.x()), float(pixel.y())},
                                    Vec2{float(size.width()), float(size.height())});
    std::optional<std::size_t> object;
    std::optional<RayHit> nearest;
    for (std::size_t i = 0; i < scene->objects.size(); ++i) {
        if (!scene->objects[i].visible) {
            continue;
        }
        const std::optional<RayHit> hit = scene->objects[i].mesh.raycast(ray);
        if (hit && (!nearest || hit->distance < nearest->distance)) {
            nearest = hit;
            object = i;
        }
    }
    if (!object) {
        emit message(tr("There is no surface there: pick an edge on the object's centre line."));
        return true;
    }
    const MultiresMesh& mesh = scene->objects[*object].mesh;
    const Mesh& base = mesh.base();
    const uint32_t face = baseFaceOf(mesh, mesh.activeLevel(), nearest->face);
    const std::span<const uint32_t> corners = base.faceVertices(face);
    uint32_t a = corners[0];
    uint32_t b = corners[1 % corners.size()];
    float best = -1.0f;
    for (std::size_t j = 0; j < corners.size(); ++j) {
        const uint32_t p = corners[j];
        const uint32_t q = corners[(j + 1) % corners.size()];
        const float d = squaredDistanceToSegment(nearest->point, base.positions[p], base.positions[q]);
        if (best < 0.0f || d < best) {
            best = d;
            a = p;
            b = q;
        }
    }
    MirrorResult result = buildTopologicalMirror(base, a, b);
    ObjectState& objectState = state(*object);
    if (result.ok()) {
        objectState.topology = std::make_shared<LevelMirrors>(base, std::move(result.map));
    } else {
        objectState.topology.reset();
    }
    if (result.ok() && !needsTopology(m_choice)) {
        setChoice(Choice::Topological); // what a picked centre edge is for
    }
    describe();
    if (!result.ok()) {
        emit message(tr("That edge is not on a centre line of a mirror-symmetric mesh; nothing mirrors "
                        "topologically."));
    } else {
        emit message(m_details);
    }
    return true;
}

sculpt::StrokeSymmetry SymmetryController::strokeSymmetry(std::size_t object, const MultiresMesh& mesh) {
    sculpt::StrokeSymmetry symmetry;
    const sculpt::SymmetryAxis axis = axisOf(m_choice);
    switch (m_choice) {
    case Choice::Off: return symmetry;
    case Choice::WorldX:
    case Choice::WorldY:
    case Choice::WorldZ:
        symmetry.mode = sculpt::SymmetryMode::World;
        symmetry.plane = sculpt::MirrorPlane{Vec3{}, axis};
        return symmetry;
    case Choice::LocalX:
    case Choice::LocalY:
    case Choice::LocalZ: {
        ObjectState& objectState = state(object);
        if (!objectState.localCentre) {
            const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
            if (!lock.owns_lock()) {
                emit message(tr("Cré is still sculpting; the stroke was not mirrored."));
                return symmetry;
            }
            objectState.localCentre = boundsOf(mesh.base().positions).center();
        }
        symmetry.mode = sculpt::SymmetryMode::Local;
        symmetry.plane = sculpt::MirrorPlane{*objectState.localCentre, axis};
        symmetry.planeTolerance = 1e-5f; // 2c - x rounds once off the origin
        return symmetry;
    }
    case Choice::Tangent:
    case Choice::Topological: {
        ObjectState& objectState = state(object);
        if (!objectState.topology) {
            const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
            if (lock.owns_lock()) {
                detect(objectState, mesh);
                describe();
            }
        }
        symmetry.mode =
            m_choice == Choice::Tangent ? sculpt::SymmetryMode::Tangent : sculpt::SymmetryMode::Topological;
        symmetry.topology = objectState.topology; // null: the stroke sculpts one side and says why
        return symmetry;
    }
    }
    return symmetry;
}

bool SymmetryController::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_viewport && m_pickArmed && event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        m_pickArmed = false;
        emit message(tr("Picking the centre edge was cancelled."));
    }
    return false; // observe only
}

void SymmetryController::setStatus(QString status, QString details) {
    if (status != m_status || details != m_details) {
        m_status = std::move(status);
        m_details = std::move(details);
        emit statusChanged();
    }
}

void SymmetryController::describe() {
    const sculpt::SymmetryAxis axis = axisOf(m_choice);
    const QString letter = axisLetter(axis);
    switch (m_choice) {
    case Choice::Off: setStatus(tr("Mirror off"), tr("Strokes are not mirrored.")); return;
    case Choice::WorldX:
    case Choice::WorldY:
    case Choice::WorldZ:
        setStatus(tr("World %1 plane").arg(letter),
                  tr("Strokes are mirrored across the world %1 plane, through the origin.").arg(letter));
        return;
    case Choice::LocalX:
    case Choice::LocalY:
    case Choice::LocalZ:
        setStatus(tr("Object's %1 plane").arg(letter),
                  tr("Strokes are mirrored across the object's own %1 plane, through the centre of its "
                     "bounds.")
                      .arg(letter));
        return;
    case Choice::Tangent:
    case Choice::Topological: break;
    }
    // Tangent and Topological both pair the halves by topology (ADR-012); the messages name
    // the mode chosen (QA 2026-10: Tangent said "Topological mirror found").
    const bool tangent = m_choice == Choice::Tangent;
    const std::optional<std::size_t> object = m_levels->targetObject();
    const LevelMirrors* topology =
        object && *object < m_objects.size() ? m_objects[*object].topology.get() : nullptr;
    if (topology == nullptr) {
        const QString how =
            tr("Choose Find Centre Edge, or Pick Centre Edge and click an edge on the centre line.");
        if (tangent) {
            setStatus(tr("No tangent mirror found"),
                      tr("No mirror found for this object: tangent mirroring pairs its two halves by their "
                         "topology, so strokes sculpt one side.") +
                          QLatin1Char(' ') + how);
        } else {
            setStatus(tr("No topological mirror found"),
                      tr("No topological mirror found for this object: strokes sculpt one side.") +
                          QLatin1Char(' ') + how);
        }
        return;
    }
    const MirrorMap& map = topology->baseMap();
    const QLocale locale;
    const QString paired = locale.toString(map.mappedVertices);
    const QString total = locale.toString(qulonglong(map.vertex.size()));
    const QString centre = locale.toString(map.centreVertices);
    if (tangent) {
        setStatus(
            tr("Tangent: %1 of %2 paired").arg(paired, total),
            tr("Tangent mirror: strokes are mirrored along the surface between the halves; %1 of %2 base "
               "vertices paired, %3 on the centre line.")
                .arg(paired, total, centre));
    } else {
        setStatus(tr("Topological: %1 of %2 paired").arg(paired, total),
                  tr("Topological mirror found: %1 of %2 base vertices paired, %3 on the centre line.")
                      .arg(paired, total, centre));
    }
}

QString SymmetryController::unmirroredStrokeMessage() const {
    if (m_choice == Choice::Tangent) {
        return tr(
            "The stroke was not mirrored: tangent mirroring found no pairing of this object's two halves "
            "that fits it. Use Find Centre Edge or Pick Centre Edge.");
    }
    return tr(
        "The stroke was not mirrored: this object has no topological mirror that fits it. Use Find Centre "
        "Edge or Pick Centre Edge.");
}

} // namespace cre::app