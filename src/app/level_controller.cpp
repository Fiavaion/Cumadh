#include "app/level_controller.h"

#include "app/objects_dock.h"
#include "app/preferences/app_preferences.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "core/undo/level_commands.h"
#include "core/undo/undo_stack.h"
#include "platform/crash_handler.h"
#include "platform/process_memory.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QLocale>
#include <QMessageBox>
#include <QThread>
#include <QWidget>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <climits>
#include <exception>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cumadh::app {
namespace {

constexpr uint64_t kMiB = 1024ull * 1024ull;

QString bytesText(uint64_t bytes) {
    return QLocale().formattedDataSize(static_cast<qint64>(bytes), 1, QLocale::DataSizeTraditionalFormat);
}

} // namespace

LevelController::LevelController(VulkanViewport* viewport, ObjectsDock* objects, QWidget* dialogParent)
    : QObject(dialogParent), m_viewport(viewport), m_objects(objects), m_dialogParent(dialogParent) {
    // The Edit menu follows the history (its listener hears every change).
    m_history.setListener([this](UndoEvent, const Command*) { emit historyChanged(); });
    // ADR-010: the history's cap is a share of the RAM the platform layer reports.
    if (const std::optional<platform::SystemMemory> system = platform::systemMemory()) {
        m_history.setByteBudget(undoBudgetForRam(system->totalBytes, kHistoryShareOfRam));
    }
    // Commands point into the meshes of the scene they were recorded on.
    connect(m_viewport, &VulkanViewport::sceneChanged, this, [this] {
        if (!m_history.clear()) {
            m_clearWhenIdle = true; // a command is lent to the worker: cleared when it is back
        }
    });
}

LevelController::~LevelController() { shutDown(); }

void LevelController::shutDown() {
    m_shutDown = true;
    if (m_worker != nullptr) {
        m_worker->wait(); // it holds the scene and writes into it; let it finish
    }
}

std::optional<std::size_t> LevelController::targetObject() const {
    const Scene* scene = m_viewport->scene();
    if (scene == nullptr || scene->objects.empty()) {
        return std::nullopt;
    }
    const std::optional<std::size_t> current = m_objects->currentObject();
    return current && *current < scene->objects.size() ? *current : 0;
}

MultiresMesh* LevelController::targetMesh(std::size_t* index) const {
    const std::optional<std::size_t> target = targetObject();
    if (!target) {
        return nullptr;
    }
    *index = *target;
    return &m_viewport->sharedScene()->objects[*target].mesh;
}

QString LevelController::objectName(std::size_t index) const {
    return QString::fromStdString(m_viewport->scene()->objects[index].name);
}

QString LevelController::indicatorText() const {
    std::size_t index = 0;
    const MultiresMesh* mesh = targetMesh(&index);
    if (mesh == nullptr) {
        return tr("No object");
    }
    //: %1 object name, %2 its shown subdivision level, %3 its highest level (0 = the base mesh)
    QString text =
        tr("%1: level %2 of 0–%3").arg(objectName(index)).arg(mesh->activeLevel()).arg(mesh->highestLevel());
    if (m_busy) {
        text += QLatin1Char(' ') + tr("(working…)");
    }
    return text;
}

MemoryBudget LevelController::budget() const {
    if (m_budgetOverride) {
        return *m_budgetOverride;
    }
    const MultiresBudgetPreferences preferences = loadMultiresBudget();
    MemoryBudget budget;
    if (preferences.memoryMiB > 0) {
        budget.cpuBytes = preferences.memoryMiB * kMiB;
    } else if (const std::optional<platform::SystemMemory> system = platform::systemMemory()) {
        budget.cpuBytes = system->totalBytes / 4 * 3;
    }
    if (preferences.gpuMiB > 0) {
        budget.gpuBytes = preferences.gpuMiB * kMiB;
    } else {
        budget.gpuBytes = m_viewport->deviceLocalBytes() / 4 * 3; // 0 (no limit) before the renderer runs
    }
    return budget;
}

void LevelController::setBusy(bool busy) {
    if (m_busy != busy) {
        m_busy = busy;
        emit busyChanged(busy);
        emit levelsChanged(); // the indicator says "working"
    }
}

bool LevelController::refuseWhileBusy() {
    if (m_shutDown) {
        return true; // the window is closing
    }
    if (m_busy) {
        emit message(tr("Cumadh is still working on the last command; try again when it has finished."));
        return true;
    }
    if (m_strokeBusy && m_strokeBusy()) {
        emit message(tr("A stroke is still being applied; try again when it has finished."));
        return true;
    }
    return false;
}

void LevelController::fail(const QString& text) {
    spdlog::error("{}", text.toStdString());
    setBusy(false);
    emit message(text);
    emit levelsChanged();
    emit historyChanged();
    // Not modal to the event loop: scripted runs keep going (as showRenderError).
    auto* box = new QMessageBox(QMessageBox::Warning, tr("Subdivision Levels"), text, QMessageBox::Ok,
                                m_dialogParent);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void LevelController::runInBackground(std::function<QString()> work,
                                      std::function<void(const QString&)> then) {
    setBusy(true);
    auto error = std::make_shared<QString>();
    QThread* worker = QThread::create([work = std::move(work), error] {
        platform::prepareThreadForCrashes(); // a stack overflow here still gets a crash file (TD-045)
        try {
            *error = work();
        } catch (const std::bad_alloc&) {
            *error = tr("There is not enough memory.");
        } catch (const std::exception& e) {
            *error = QString::fromUtf8(e.what());
        }
    });
    worker->setParent(this); // deleted with the controller if shutDown() waited for it
    m_worker = worker;
    connect(worker, &QThread::finished, this, [this, worker, error, then = std::move(then)] {
        worker->deleteLater();
        m_worker = nullptr;
        if (!m_shutDown) {
            then(*error);
        }
    });
    worker->start();
}

void LevelController::show(std::size_t index, std::size_t level, std::function<void()> then) {
    setBusy(true);
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (scene->objects[index].mesh.levelBvh(level) != nullptr) {
        upload(index, level, std::move(then));
        return;
    }
    // Its BVH (the vertex order on the GPU) takes about a second per 40 M vertices:
    // built on the worker.
    runInBackground(
        [scene, index, level] {
            std::string error;
            return scene->objects[index].mesh.prepareLevel(level, &error) ? QString()
                                                                          : QString::fromStdString(error);
        },
        [this, scene, index, level, then = std::move(then)](const QString& error) {
            if (!error.isEmpty()) {
                fail(tr("Level %1 could not be shown: %2").arg(level).arg(error));
            } else if (scene != m_viewport->sharedScene()) {
                setBusy(false);
            } else {
                setBusy(true);
                upload(index, level, then);
            }
        });
}

void LevelController::upload(std::size_t index, std::size_t level, std::function<void()> then) {
    m_viewport->showLevel(index, level, [this, then = std::move(then)](const QString& error) {
        if (!error.isEmpty()) {
            fail(error);
            return;
        }
        if (then) {
            then();
        }
        setBusy(false);
        emit levelsChanged();
        emit historyChanged();
    });
}

void LevelController::addLevel() {
    std::size_t index = 0;
    MultiresMesh* mesh = targetMesh(&index);
    if (mesh == nullptr || refuseWhileBusy()) {
        return;
    }
    // MUDBOX_PARITY §7 "memory warning above estimate": refuse before building anything.
    // The history's memory counts too: after Delete Highest Level it holds that level.
    const std::size_t newLevel = mesh->levelCount();
    const MemoryBudget limit = budget();
    MemoryEstimate estimate;
    const uint64_t historyBytes = m_history.totalBytes();
    if (!mesh->fitsBudget(limit, &estimate, historyBytes)) {
        //: %5 memory the levels hold, %6 memory the undo history holds
        const QString text =
            tr("Level %1 of %2 was not added. It would need about %3 of memory (%4 at the peak while it "
               "is built, on top of the %5 the levels hold now and the %6 the undo history holds) and %7 "
               "of GPU memory; the budget is %8 of memory and %9 of GPU memory. The budget can be "
               "changed in preferences.ini (multires/memoryBudgetMiB, multires/gpuBudgetMiB).")
                .arg(newLevel)
                .arg(objectName(index))
                .arg(bytesText(estimate.cpuBytes))
                .arg(bytesText(estimate.cpuBytes + estimate.transientBytes))
                .arg(bytesText(mesh->allocatedBytes()))
                .arg(bytesText(historyBytes))
                .arg(bytesText(estimate.gpuBytes))
                .arg(limit.cpuBytes == 0 ? tr("unlimited") : bytesText(limit.cpuBytes))
                .arg(limit.gpuBytes == 0 ? tr("unlimited") : bytesText(limit.gpuBytes));
        spdlog::warn("{}", text.toStdString());
        emit refused(text);
        emit message(text);
        auto* box = new QMessageBox(QMessageBox::Warning, tr("Add New Subdivision Level"), text,
                                    QMessageBox::Ok, m_dialogParent);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
        return;
    }

    // Built on a worker, with its BVH: the scene stays alive through the shared pointer,
    // and the new level is appended back here, where everything else reads the object,
    // by an undoable command.
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    auto built = std::make_shared<std::optional<MultiresLevel>>();
    auto timer = std::make_shared<QElapsedTimer>();
    timer->start();
    emit message(tr("Adding level %1 to %2…").arg(newLevel).arg(objectName(index)));
    runInBackground(
        [scene, index, built] {
            MultiresMesh& target = scene->objects[index].mesh;
            std::string error;
            if (!target.updateThrough(target.highestLevel(), &error)) {
                return QString::fromStdString(error); // stale levels above the shown one
            }
            LevelBuild build = target.buildNextLevel(true);
            if (!build.level) {
                return QString::fromStdString(build.error);
            }
            *built = std::move(build.level);
            return QString();
        },
        [this, scene, index, built, newLevel, timer](const QString& error) {
            if (!error.isEmpty()) {
                fail(tr("Level %1 could not be added: %2").arg(newLevel).arg(error));
                return;
            }
            if (scene != m_viewport->sharedScene()) {
                setBusy(false); // a new scene arrived meanwhile: the level belongs to the old one
                return;
            }
            MultiresMesh& target = scene->objects[index].mesh;
            if (!m_history.execute(std::make_unique<AddLevelCommand>(target, std::move(**built)))) {
                fail(tr("Level %1 could not be added: its level below changed while it was built.")
                         .arg(newLevel));
                return;
            }
            built->reset();
            show(index, newLevel, [this, scene, index, newLevel, timer] {
                const uint32_t faces = scene->objects[index].mesh.active().faceCount();
                //: %1 object, %2 level number, %3 "6,144 faces", %4 seconds
                const QString text =
                    tr("%1: added level %2 (%3) in %4 s")
                        .arg(objectName(index))
                        .arg(newLevel)
                        .arg(tr("%Ln faces", nullptr, static_cast<int>(std::min<uint32_t>(faces, INT_MAX))))
                        .arg(QLocale().toString(static_cast<double>(timer->elapsed()) / 1000.0, 'f', 1));
                spdlog::info("{}", text.toStdString());
                emit message(text);
            });
        });
}

void LevelController::stepUp() {
    std::size_t index = 0;
    MultiresMesh* mesh = targetMesh(&index);
    if (mesh == nullptr || refuseWhileBusy()) {
        return;
    }
    const std::size_t level = mesh->activeLevel() + 1;
    if (level > mesh->highestLevel()) {
        emit message(tr("%1 is at its highest level (%2).").arg(objectName(index)).arg(mesh->highestLevel()));
        return;
    }
    if (mesh->isCurrent(level)) {
        show(index, level);
        return;
    }
    // A level below was edited: re-smooth up to this one first (ARCHITECTURE §2.2) and
    // build its BVH, on the worker, since it can take seconds on dense levels.
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    emit message(tr("Updating level %1 of %2…").arg(level).arg(objectName(index)));
    runInBackground(
        [scene, index, level] {
            std::string error;
            return scene->objects[index].mesh.prepareLevel(level, &error) ? QString()
                                                                          : QString::fromStdString(error);
        },
        [this, scene, index, level](const QString& error) {
            if (!error.isEmpty()) {
                fail(tr("Level %1 could not be updated: %2").arg(level).arg(error));
            } else if (scene != m_viewport->sharedScene()) {
                setBusy(false);
            } else {
                show(index, level);
            }
        });
}

void LevelController::stepDown() {
    std::size_t index = 0;
    MultiresMesh* mesh = targetMesh(&index);
    if (mesh == nullptr || refuseWhileBusy()) {
        return;
    }
    if (mesh->activeLevel() == 0) {
        emit message(tr("%1 is at its base level.").arg(objectName(index)));
        return;
    }
    show(index, mesh->activeLevel() - 1); // levels below the shown one are always current
}

void LevelController::deleteHighestLevel() {
    std::size_t index = 0;
    MultiresMesh* mesh = targetMesh(&index);
    // An upload may still read the levels (as deleteLowerLevels): with another level shown
    // the command runs here, with no show() before it to wait for the render thread.
    if (mesh == nullptr || refuseWhileBusy() || !m_viewport->finishRenderJobs()) {
        return;
    }
    const std::size_t highest = mesh->highestLevel();
    if (highest == 0) {
        emit message(tr("%1 has no level above its base.").arg(objectName(index)));
        return;
    }
    const auto remove = [this, index, highest] {
        MultiresMesh& target = m_viewport->sharedScene()->objects[index].mesh;
        if (m_history.execute(std::make_unique<DeleteHighestLevelCommand>(target))) {
            emit message(tr("%1: deleted level %2").arg(objectName(index)).arg(highest));
        }
        emit levelsChanged();
    };
    if (mesh->activeLevel() == highest) {
        show(index, highest - 1, remove); // show the level below first
    } else {
        remove();
    }
}

void LevelController::deleteLowerLevels() {
    std::size_t index = 0;
    MultiresMesh* mesh = targetMesh(&index);
    if (mesh == nullptr || refuseWhileBusy()) {
        return;
    }
    const std::size_t active = mesh->activeLevel();
    if (active == 0) {
        emit message(tr("%1 has no level below the one shown.").arg(objectName(index)));
        return;
    }
    // The shown mesh stays the same (it becomes level 0), but its BVH, and with it the
    // vertex order of its GPU buffers, is rebuilt on the new base: shown again.
    if (!m_viewport->finishRenderJobs()) {
        return; // an upload may still read the levels: do not delete them
    }
    if (!m_history.execute(std::make_unique<DeleteLowerLevelsCommand>(*mesh))) {
        return;
    }
    show(index, 0, [this, index, active] {
        emit message(tr("%1: level %2 is now the base").arg(objectName(index)).arg(active));
    });
}

} // namespace cumadh::app
