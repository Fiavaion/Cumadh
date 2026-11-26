#include "app/guide_controller.h"

#include "app/guide_stroke_job.h"
#include "app/level_controller.h"
#include "app/symmetry_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/multires/guide_curves.h"
#include "core/scene/scene.h"
#include "core/undo/guide_commands.h"

#include <QTimer>

#include <mutex>
#include <utility>

namespace cumadh::app {
namespace {

// How far the overlay's points stand off the surface, as a share of the shown level's size:
// enough that the surface does not hide the lines between two points, too little to see.
constexpr float kLift = 0.002f;
constexpr int kRetryMs = 50;

} // namespace

GuideController::GuideController(VulkanViewport* viewport, LevelController* levels,
                                 SymmetryController* symmetry, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_levels(levels), m_symmetry(symmetry) {
    connect(m_levels, &LevelController::historyChanged, this, &GuideController::refreshOverlay);
    connect(m_viewport, &VulkanViewport::sceneChanged, this, &GuideController::refreshOverlay);
    connect(m_viewport, &VulkanViewport::objectLevelChanged, this, &GuideController::refreshOverlay);
    connect(m_viewport, &VulkanViewport::objectVisibilityChanged, this, &GuideController::refreshOverlay);
}

void GuideController::setDrawMode(bool on) {
    if (on != m_drawMode) {
        m_drawMode = on;
        emit drawModeChanged(on);
        if (on) {
            emit message(tr("Draw guide curves on the model for the remesher; hold Ctrl to erase them."));
        }
    }
}

void GuideController::setShowGuides(bool on) {
    if (on != m_show) {
        m_show = on;
        publish();
    }
}

std::unique_ptr<sculpt::WorkerStroke> GuideController::makeStroke(std::size_t object, const Camera& camera,
                                                                  float brushPixels, bool erase,
                                                                  QString* refusal) {
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!scene || object >= scene->objects.size()) {
        if (refusal != nullptr) {
            *refusal = tr("The model is no longer in the scene.");
        }
        return nullptr;
    }
    sculpt::StrokeSymmetry symmetry;
    if (m_symmetry != nullptr) {
        symmetry = m_symmetry->strokeSymmetry(object, scene->objects[object].mesh);
    }
    // The job shares ownership of the scene through both pointers (ADR-011).
    std::shared_ptr<GuideCurves> guides(scene, &scene->objects[object].guides);
    auto preview = [this](std::vector<Vec3> points) {
        QMetaObject::invokeMethod(
            this, [this, points = std::move(points)]() mutable { showPreview(std::move(points)); },
            Qt::QueuedConnection);
    };
    return std::make_unique<GuideStrokeJob>(m_viewport->sharedMesh(object), std::move(guides), camera,
                                            erase ? GuideStrokeJob::Mode::Erase : GuideStrokeJob::Mode::Draw,
                                            brushPixels, std::move(symmetry), std::move(preview));
}

std::optional<std::size_t> GuideController::curveCount(std::size_t object) const {
    const Scene* scene = m_viewport->scene();
    if (scene == nullptr || object >= scene->objects.size()) {
        return 0;
    }
    // A guide stroke's end writes the curves on the stroke worker, under the mesh lock.
    const std::unique_lock<std::timed_mutex> meshes = m_viewport->tryLockMeshes();
    if (!meshes.owns_lock()) {
        return std::nullopt;
    }
    const SceneObject& o = scene->objects[object];
    return o.guides.matches(o.mesh.base()) ? o.guides.curves.size() : 0;
}

bool GuideController::clear() {
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    const std::optional<std::size_t> object = m_levels->targetObject();
    if (!m_levels->idle()) {
        emit message(tr("Cumadh is still working on the last command; the guide curves were not cleared."));
        return false;
    }
    if (!scene || !object || scene->objects[*object].guides.empty()) {
        emit message(tr("The model has no guide curves to clear."));
        return false;
    }
    GuideCurves& guides = scene->objects[*object].guides;
    m_levels->runLayerCommand(
        *object, std::make_unique<GuideCurvesCommand>(guides, guides, GuideCurves{}, kClearGuideCurvesLabel),
        tr("Cleared the guide curves of \"%1\".").arg(QString::fromStdString(scene->objects[*object].name)));
    return true;
}

void GuideController::refreshOverlay() {
    const Scene* scene = m_viewport->scene();
    m_lines.clear();
    if (scene != nullptr) {
        const std::unique_lock<std::timed_mutex> meshes = m_viewport->tryLockMeshes();
        if (!meshes.owns_lock()) {
            if (!m_retryQueued) { // a worker writes the meshes: try again shortly
                m_retryQueued = true;
                QTimer::singleShot(kRetryMs, this, [this] {
                    m_retryQueued = false;
                    refreshOverlay();
                });
            }
            return;
        }
        for (const SceneObject& object : scene->objects) {
            if (!object.visible || object.guides.empty() || !object.guides.matches(object.mesh.base())) {
                continue;
            }
            const MultiresMesh& mesh = object.mesh;
            const std::size_t level = mesh.activeLevel();
            float lift = 0.0f;
            if (const LevelBvh* bvh = mesh.levelBvh(level); bvh != nullptr && !bvh->nodes().empty()) {
                lift = kLift * length(bvh->nodes().front().bounds.size());
            }
            for (const GuideCurve& curve : object.guides.curves) {
                std::optional<Vec3> previous;
                for (const SurfaceAnchor& anchor : curve.points) {
                    const std::optional<AnchorPoint> point = evaluateAnchor(mesh, level, anchor);
                    if (!point) {
                        continue;
                    }
                    const Vec3 p = point->position + point->normal * lift;
                    if (previous) {
                        m_lines.push_back(*previous);
                        m_lines.push_back(p);
                    }
                    previous = p;
                }
            }
        }
    }
    publish();
}

void GuideController::showPreview(std::vector<Vec3> points) {
    m_preview = std::move(points);
    publish();
}

void GuideController::publish() {
    if (!m_show || (m_lines.empty() && m_preview.size() < 2)) {
        m_viewport->setGuideLines(nullptr);
        return;
    }
    auto lines = std::make_shared<std::vector<Vec3>>(m_lines);
    for (std::size_t i = 1; i < m_preview.size(); ++i) {
        lines->push_back(m_preview[i - 1]);
        lines->push_back(m_preview[i]);
    }
    m_viewport->setGuideLines(std::move(lines));
}

} // namespace cumadh::app
