#include "app/remesh_controller.h"

#include "app/background_job.h"
#include "app/level_controller.h"
#include "app/objects_dock.h"
#include "app/paint_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/math/bounds.h"
#include "core/scene/scene.h"
#include "remesh/remesh.h"
#include "remesh/remesh_command.h"

#include <QMessageBox>
#include <QStringList>

#include <memory>
#include <mutex>

namespace cumadh::app {

namespace {

struct Outcome {
    remesh::RemeshResult result;
};

} // namespace

RemeshController::RemeshController(QWidget* window, VulkanViewport* viewport, ObjectsDock* objects,
                                   LevelController* levels, PaintController* paint,
                                   std::function<QString()> refusal)
    : QObject(window), m_window(window), m_viewport(viewport), m_objects(objects), m_levels(levels),
      m_paint(paint), m_refusal(std::move(refusal)) {
    m_levels->setHistoryStepHook([this](Command& command, bool) { swapPaint(command); });
}

void RemeshController::showDialog() {
    const Scene* scene = m_viewport->scene();
    std::vector<RemeshObject> objects;
    if (scene != nullptr) {
        // The stroke worker writes the meshes and guide curves under the mesh lock.
        const std::unique_lock<std::timed_mutex> meshes = m_viewport->tryLockMeshes();
        if (!meshes.owns_lock()) {
            emit message(tr("Cumadh is still working on the last command; try again when it has finished."));
            return;
        }
        for (const SceneObject& object : scene->objects) {
            RemeshObject offered;
            offered.name = QString::fromStdString(object.name);
            offered.levels = object.mesh.levelCount();
            offered.activeLevel = object.mesh.activeLevel();
            offered.frozen = !object.mesh.level(object.mesh.highestLevel()).freeze.empty();
            offered.guideCurves = object.guides.matches(object.mesh.base()) ? object.guides.curves.size() : 0;
            // ADR-012's local planes: through the centre of the base's bounds.
            const Vec3 centre = boundsOf(object.mesh.base().positions).center();
            offered.localX = {0, centre.x};
            offered.localY = {1, centre.y};
            offered.localZ = {2, centre.z};
            // The dialog's memory estimate and target cap (TD-063), from what run() budgets.
            for (std::size_t k = 0; k < object.mesh.levelCount(); ++k) {
                offered.levelTriangles.push_back(remesh::remeshTriangleCount(object.mesh.level(k)));
                offered.levelSourceBytes.push_back(remesh::remeshSourceBytes(object.mesh.level(k)));
            }
            offered.heldBytes = heldBeside(object);
            objects.push_back(offered);
        }
    }
    if (objects.empty()) {
        emit message(tr("There is no model to remesh."));
        return;
    }
    auto* dialog = new RemeshDialog(std::move(objects), m_objects->currentObject().value_or(0),
                                    m_levels->budget().cpuBytes, m_window);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] { run(dialog->request()); });
    dialog->open();
}

uint64_t RemeshController::heldBeside(const SceneObject& object) const {
    // The old mesh stays in memory (on the history) beside the new one.
    return object.mesh.allocatedBytes() + object.mesh.indexBytes() + m_levels->history().totalBytes();
}

void RemeshController::report(bool ok, const QString& text) {
    emit message(text);
    emit finished(ok, text);
}

void RemeshController::run(const RemeshRequest& request, bool ask) {
    QString refused = busy() ? tr("A remesh is already running.") : m_refusal();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (refused.isEmpty() && (scene == nullptr || request.object >= scene->objects.size())) {
        refused = tr("The model is no longer in the scene.");
    }
    std::size_t level = 0;
    if (refused.isEmpty()) {
        const MultiresMesh& mesh = scene->objects[request.object].mesh;
        level = request.options.sourceLevel == remesh::kHighestLevel
                    ? mesh.highestLevel()
                    : std::min(request.options.sourceLevel, mesh.highestLevel());
        if (!mesh.isCurrent(level)) {
            refused =
                tr("Level %1 waits to be updated after an edit below it: show it (Page Up), then remesh "
                   "again.")
                    .arg(level);
        }
    }
    if (!refused.isEmpty()) {
        report(false, tr("The model was not remeshed: %1").arg(refused));
        return;
    }
    const SceneObject& object = scene->objects[request.object];
    if (ask) {
        // What the remesh changes beyond the topology (ADR-024).
        QStringList losses;
        if (m_paint->document(request.object) != nullptr) {
            losses << tr("Its paint is removed: the new mesh has no UVs.");
        }
        bool layers = false;
        for (std::size_t k = 0; k < object.mesh.levelCount(); ++k) {
            layers = layers || !object.mesh.layers(k).layers.empty();
        }
        if (layers) {
            losses << tr("Its sculpt layers are not kept: the new levels carry level %1's surface with the "
                         "visible layers in it.")
                          .arg(level);
        }
        if (level < object.mesh.highestLevel()) {
            losses << tr("The detail of the levels above level %1 is not carried over.").arg(level);
        }
        if (!losses.isEmpty()) {
            const auto answer = QMessageBox::question(
                m_window, tr("Remesh"),
                tr("Remesh \"%1\"? Undo brings the old mesh back.").arg(QString::fromStdString(object.name)) +
                    QStringLiteral("\n\n") + losses.join(QStringLiteral("\n")),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);
            if (answer != QMessageBox::Yes) {
                report(false, tr("The model was not remeshed."));
                return;
            }
        }
    }

    remesh::ReprojectSettings levels;
    levels.budget = m_levels->budget();
    levels.heldElsewhere = heldBeside(object);
    remesh::RemeshOptions options = request.options;
    options.sourceLevel = level;
    auto outcome = std::make_shared<Outcome>();
    const std::shared_ptr<std::timed_mutex> lock = m_viewport->sharedMeshLock();
    const std::size_t index = request.object;
    m_job = BackgroundJob::start(
        m_window, tr("Remesh"), tr("Remeshing…"), true,
        [scene, lock, index, level, options, useGuides = request.useGuides, levels,
         outcome](JobProgress& progress) {
            remesh::RemeshSource source;
            remesh::RemeshOptions withGuides = options;
            {
                const std::scoped_lock held(*lock);
                const SceneObject& current = scene->objects[index];
                source = remesh::takeSource(current.mesh, level);
                if (useGuides) { // ADR-026: the curves on the source level's surface
                    withGuides.guideCurves = guidePolylines(current.guides, current.mesh, level);
                }
            }
            remesh::RemeshControl control;
            control.cancel = &progress.cancel;
            control.progress = progress.report;
            outcome->result = remesh::remeshSurface(source, withGuides, levels, control);
        },
        [this, scene, index, outcome](const QString& failure) {
            m_job = nullptr;
            const remesh::RemeshResult& result = outcome->result;
            if (!failure.isEmpty()) {
                report(false, tr("Remeshing failed: %1").arg(failure));
                return;
            }
            if (result.cancelled) {
                report(false, tr("Remeshing was cancelled."));
                return;
            }
            if (!result.ok) {
                report(false, tr("Remeshing failed: %1").arg(QString::fromStdString(result.error)));
                return;
            }
            if (scene != m_viewport->sharedScene() || index >= scene->objects.size()) {
                report(false, tr("The model was not remeshed: the scene changed meanwhile."));
                return;
            }
            const remesh::RemeshReport& r = result.report;
            //: %1 object, %2 "1,200 quads", %3 "8 triangles", %n levels rebuilt
            QString done =
                tr("Remeshed \"%1\": %2, %3, %n level(s) rebuilt.", nullptr, static_cast<int>(r.levels))
                    .arg(QString::fromStdString(scene->objects[index].name))
                    .arg(tr("%Ln quads", nullptr, static_cast<int>(r.base.quads)))
                    .arg(tr("%Ln triangles", nullptr, static_cast<int>(r.base.triangles)));
            if (r.limitedByMemory) {
                //: %n levels wanted, %1 levels the memory budget allowed
                done += QStringLiteral(" ") + tr("%n level(s) were wanted; the memory budget allowed %1.",
                                                 nullptr, static_cast<int>(r.wantedLevels))
                                                  .arg(r.levels);
            }
            auto command = std::make_unique<remesh::RemeshCommand>(scene->objects[index].mesh,
                                                                   std::move(*outcome->result.mesh));
            m_applying = true;
            m_levels->runMeshCommand(
                index, std::move(command), done, [this](Command& applied) { swapPaint(applied); },
                [this, done](bool recorded) {
                    m_applying = false;
                    if (!recorded) {
                        report(false, tr("The model was not remeshed: Cumadh was busy."));
                        return;
                    }
                    emit finished(true, done);
                });
        });
}

void RemeshController::swapPaint(Command& command) {
    auto* remeshed = dynamic_cast<remesh::RemeshCommand*>(&command);
    const Scene* scene = m_viewport->scene();
    if (remeshed == nullptr || scene == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < scene->objects.size(); ++i) {
        if (&scene->objects[i].mesh == remeshed->mesh()) {
            remeshed->attachment() = m_paint->swapPaint(i, std::move(remeshed->attachment()));
            return;
        }
    }
}

void RemeshController::shutDown() {
    if (m_job != nullptr) {
        m_job->cancelAndWait();
        m_job = nullptr;
    }
}

} // namespace cumadh::app
