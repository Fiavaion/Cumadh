#include "app/displacement_import_controller.h"

#include "app/app_settings.h"
#include "app/background_job.h"
#include "app/hotkeys.h"
#include "app/layer_controller.h"
#include "app/level_controller.h"
#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/scene/scene.h"
#include "io/image/image_tiles.h"

#include <QAction>
#include <QCoreApplication>
#include <QFileInfo>
#include <QMenu>
#include <QStandardPaths>

#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace cumadh::app {
namespace {

const QString kFolderKey = QStringLiteral("displacementImport/folder");

struct Outcome {
    std::string error; // reading the map
    bake::DisplacementLayerResult layer;
};

} // namespace

DisplacementImportController::DisplacementImportController(QWidget* window, VulkanViewport* viewport,
                                                           LevelController* levels, LayerController* layers,
                                                           QMenu* meshMenu, HotkeyManager* hotkeys,
                                                           std::function<QString()> refusal)
    : QObject(window), m_window(window), m_viewport(viewport), m_levels(levels), m_layers(layers),
      m_refusal(std::move(refusal)) {
    setObjectName(QStringLiteral("displacementImport"));
    // The job only reads the mesh, but it must not outlive the window it reports to: the
    // application quits (and the window is destroyed) after this.
    connect(qApp, &QCoreApplication::aboutToQuit, this, &DisplacementImportController::shutDown);
    // MUDBOX_PARITY §6: the inverse of Extract Texture Maps, beside it in the Mesh menu.
    QAction* action = meshMenu->addAction(tr("&Import Displacement Map as Layer…"));
    action->setObjectName(QStringLiteral("mesh.importDisplacementLayer"));
    action->setStatusTip(tr("Add a sculpt layer to the current object from a displacement or vector "
                            "displacement map, read through its UVs"));
    hotkeys->registerAction(action, QString()); // MUDBOX_PARITY §8 lists no key for it
    connect(action, &QAction::triggered, this, &DisplacementImportController::showDialog);
}

DisplacementImportController::~DisplacementImportController() { shutDown(); }

void DisplacementImportController::shutDown() {
    if (m_job != nullptr) {
        m_job->cancelAndWait();
        m_job = nullptr;
    }
}

QString DisplacementImportController::refusalFor(std::size_t object,
                                                 const bake::DisplacementLayerSettings* settings) const {
    const Scene* scene = m_viewport->scene();
    if (scene == nullptr || object >= scene->objects.size()) {
        return tr("The scene has no model to add a layer to.");
    }
    const MultiresMesh& mesh = scene->objects[object].mesh;
    if (mesh.levelCount() < 2) {
        return tr("Sculpt layers live on the levels above the base: add a level first (Mesh > Add New "
                  "Subdivision Level), as many as the map was extracted from.");
    }
    if (mesh.base().uvs.empty()) {
        return tr("The model has no UVs, and a map is placed by UVs: import the mesh with the UVs the map "
                  "was made for.");
    }
    if (settings != nullptr) {
        if (settings->level == 0 || settings->level >= mesh.levelCount() ||
            settings->baseLevel >= settings->level) {
            return tr("The chosen levels do not exist or are not in order.");
        }
        if (!mesh.isCurrent(settings->level)) {
            return tr("Level %1 waits to be updated after an edit below it: show it (Page Up), then import "
                      "again.")
                .arg(settings->level);
        }
    }
    return {};
}

void DisplacementImportController::showDialog() {
    const std::optional<std::size_t> object = m_levels->targetObject();
    const QString refused =
        object ? refusalFor(*object, nullptr) : tr("The scene has no model to add a layer to.");
    if (!refused.isEmpty()) {
        report(false, tr("No layer was imported: %1").arg(refused));
        return;
    }
    const SceneObject& target = m_viewport->scene()->objects[*object];
    QString folder = appSettings().value(kFolderKey).toString();
    if (folder.isEmpty()) {
        folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    }
    // Kept until the import succeeds or the user cancels: a failed import opens it again
    // with the reason shown and the path and settings as they were (QA 2026-10: the error
    // went to the status bar only and the path was lost).
    delete m_dialog;
    auto* dialog = new DisplacementImportDialog(QString::fromStdString(target.name), target.mesh.levelCount(),
                                                target.mesh.activeLevel(), folder, m_window);
    m_dialog = dialog;
    connect(dialog, &QDialog::rejected, dialog, &QObject::deleteLater);
    connect(dialog, &QDialog::accepted, this, [this, dialog, index = *object] {
        DisplacementImportRequest request = dialog->request();
        request.object = index;
        appSettings().setValue(kFolderKey, QFileInfo(request.path).absolutePath());
        run(request);
    });
    dialog->open();
}

void DisplacementImportController::report(bool ok, const QString& text) {
    if (m_dialog != nullptr) {
        if (ok) {
            m_dialog->deleteLater();
            m_dialog = nullptr;
        } else {
            m_dialog->showProblem(text);
            m_dialog->open();
        }
    }
    emit message(text);
    emit finished(ok, text);
}

void DisplacementImportController::run(const DisplacementImportRequest& request) {
    QString refused = busy() ? tr("A displacement map is already being imported.") : m_refusal();
    if (refused.isEmpty() && !m_levels->idle()) {
        refused = tr("Another job is running; import again when it has finished.");
    }
    if (refused.isEmpty()) {
        refused = refusalFor(request.object, &request.settings);
    }
    if (refused.isEmpty() && request.path.isEmpty()) {
        refused = tr("No map file was given.");
    }
    if (!refused.isEmpty()) {
        report(false, tr("No layer was imported: %1").arg(refused));
        return;
    }
    m_running = true;
    auto outcome = std::make_shared<Outcome>();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    const std::shared_ptr<std::timed_mutex> lock = m_viewport->sharedMeshLock();
    m_job = BackgroundJob::start(
        m_window, tr("Import Displacement Map as Layer"), tr("Reading the map…"), true,
        [scene, lock, request, outcome](JobProgress& progress) {
            io::ImageTilesResult read = io::readImageTiles(toPath(request.path));
            if (!read.ok()) {
                outcome->error = read.error;
                return;
            }
            std::vector<bake::DisplacementTile> tiles;
            tiles.reserve(read.tiles.size());
            for (io::ImageTile& tile : read.tiles) {
                tiles.push_back({tile.udim, std::move(tile.image)});
            }
            progress.report(0.1);
            bake::BakeControl control;
            control.cancel = &progress.cancel;
            control.progress = [&progress](double fraction) { progress.report(0.1 + 0.9 * fraction); };
            const std::scoped_lock held(*lock); // the mesh is only read
            outcome->layer = bake::displacementLayer(scene->objects[request.object].mesh, tiles,
                                                     request.settings, control);
        },
        [this, scene, outcome, request](const QString& failure) {
            m_job = nullptr;
            const bake::DisplacementLayerResult& layer = outcome->layer;
            QString failed;
            if (!failure.isEmpty()) {
                failed = failure;
            } else if (!outcome->error.empty()) {
                failed = QString::fromStdString(outcome->error);
            } else if (layer.cancelled) {
                m_running = false;
                report(false, tr("The import was cancelled; no layer was added."));
                return;
            } else if (!layer.ok) {
                failed = QString::fromStdString(layer.error);
            } else if (scene != m_viewport->sharedScene() || request.object >= scene->objects.size()) {
                failed = tr("the scene changed meanwhile");
            }
            if (!failed.isEmpty()) {
                m_running = false;
                report(false, tr("No layer was imported: %1").arg(failed));
                return;
            }
            const QString name = QFileInfo(request.path).fileName();
            QString done = tr("Imported %1 as layer \"%2\" on level %3 of %4.")
                               .arg(name, request.layerName)
                               .arg(request.settings.level)
                               .arg(QString::fromStdString(scene->objects[request.object].name));
            if (layer.movedVertices == 0) {
                done +=
                    QStringLiteral(" ") + tr("The map moved nothing: check its type, midpoint and scale.");
            }
            if (layer.verticesWithoutMap > 0) {
                done += QStringLiteral(" ") + tr("%n vertices have no map: their UVs lie on tiles the map "
                                                 "does not have.",
                                                 nullptr, static_cast<int>(layer.verticesWithoutMap));
            }
            if (layer.nonFiniteSamples > 0) {
                done +=
                    QStringLiteral(" ") + tr("The map holds invalid (NaN or infinite) values, read as 0.");
            }
            MultiresMesh& mesh = scene->objects[request.object].mesh;
            const std::size_t level = request.settings.level;
            auto command = std::make_unique<bake::ImportLayerCommand>(
                mesh, level, request.layerName.toStdString(), std::move(outcome->layer.offsets));
            m_levels->runLayerCommand(
                request.object, std::move(command), done, [this, scene, request, level, done](bool applied) {
                    m_running = false;
                    if (!applied) {
                        report(false, tr("No layer was imported: another job was running, or the "
                                         "level no longer matches the map's layer."));
                        return;
                    }
                    const LayerStack& stack = scene->objects[request.object].mesh.layers(level);
                    if (m_levels->targetObject() == request.object && !stack.layers.empty()) {
                        m_layers->setCurrentLayer(stack.layers.back().id);
                    }
                    if (m_dialog != nullptr) {
                        m_dialog->deleteLater();
                        m_dialog = nullptr;
                    }
                    emit finished(true, done); // the level controller showed it
                });
        });
}

} // namespace cumadh::app
