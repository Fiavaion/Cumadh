#include "app/project_controller.h"

#include "app/background_job.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/material_controller.h"
#include "app/paint_controller.h"
#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/scene/scene.h"
#include "io/project/project.h"

#include "app/app_settings.h"
#include <QAction>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <mutex>

namespace cumadh::app {

namespace {

constexpr int kRecentFiles = 10;
const QString kRecentKey = QStringLiteral("project/recentFiles");

// Cumadh was called Cré until 2026-11-25 (ADR-033): Open also lists the .cre projects it
// saved then (PRD D11 "never break backward reads"); Save As always writes .cumadh.
QString openFilter() { return QObject::tr("Cumadh projects (*.cumadh *.cre)"); }
QString saveFilter() { return QObject::tr("Cumadh projects (*.cumadh)"); }

// `path` with a pre-rename .cre extension swapped for .cumadh; other paths unchanged.
QString withCurrentExtension(const QString& path) {
    if (path.endsWith(QStringLiteral(".cre"), Qt::CaseInsensitive)) {
        return path.chopped(4) + QStringLiteral(".cumadh");
    }
    return path;
}

} // namespace

ProjectController::ProjectController(QWidget* window, VulkanViewport* viewport, LevelController* levels,
                                     MaterialController* materials, LightingController* lighting,
                                     std::function<QString()> refusal)
    : QObject(window), m_window(window), m_viewport(viewport), m_levels(levels), m_materials(materials),
      m_lighting(lighting), m_refusal(std::move(refusal)), m_untitledName(tr("Untitled")) {
    m_saved = snapshot();
    connect(m_levels, &LevelController::historyChanged, this, &ProjectController::refresh);
    connect(m_materials, &MaterialController::changed, this, &ProjectController::refresh);
    connect(m_lighting, &LightingController::changed, this, &ProjectController::refresh);
    connect(m_viewport, &VulkanViewport::objectVisibilityChanged, this, &ProjectController::refresh);
    connect(m_viewport, &VulkanViewport::sceneChanged, this, &ProjectController::sceneReplaced);
    refresh();
}

ProjectController::Saved ProjectController::snapshot() const {
    Saved saved;
    saved.lights = m_lighting->rig();
    if (const Scene* scene = m_viewport->scene()) {
        for (std::size_t i = 0; i < scene->objects.size(); ++i) {
            saved.materials.push_back(m_materials->materialOf(i));
            saved.visible.push_back(scene->objects[i].visible);
        }
    }
    return saved;
}

bool ProjectController::isModified() const {
    if (m_recovered || !m_levels->history().isClean()) {
        return true;
    }
    const Saved now = snapshot();
    return now.materials != m_saved.materials || !(now.lights == m_saved.lights) ||
           now.visible != m_saved.visible;
}

QString ProjectController::displayName() const {
    return m_path.isEmpty() ? m_untitledName : QFileInfo(m_path).completeBaseName();
}

void ProjectController::refresh() {
    //: The window title: %1 the project's name; [*] marks unsaved changes.
    m_window->setWindowTitle(tr("%1[*] - Cumadh").arg(displayName()));
    m_window->setWindowModified(isModified());
    emit stateChanged();
}

void ProjectController::sceneReplaced() {
    if (!m_replacing) {
        // Import (or anything else) replaced the scene: an untitled, unsaved project now.
        m_recovered = false;
        m_path.clear();
        const Scene* scene = m_viewport->scene();
        m_untitledName = scene != nullptr && !scene->objects.empty()
                             ? QString::fromStdString(scene->objects.front().name)
                             : tr("Untitled");
        m_saved = Saved{};
    }
    // After whoever replaced the scene has set its own title.
    QTimer::singleShot(0, this, &ProjectController::refresh);
}

QString ProjectController::refusedBecause() const {
    if (m_job != nullptr) {
        return tr("A project is being opened or saved.");
    }
    return m_refusal();
}

void ProjectController::setPath(const QString& path) {
    m_path = path;
    if (!path.isEmpty()) {
        addRecent(path);
    }
}

// ---- New ----

bool ProjectController::replaceWithEmpty(QString* error) {
    if (const QString busy = refusedBecause(); !busy.isEmpty()) {
        if (error != nullptr) {
            *error = busy;
        }
        return false;
    }
    // The new scene also clears the paint: PaintController follows sceneChanged.
    m_replacing = true;
    QString failure;
    const bool ok = m_viewport->setScene(std::make_shared<Scene>(), &failure);
    m_replacing = false;
    m_path.clear();
    m_recovered = false;
    m_untitledName = tr("Untitled");
    m_lighting->setRig(defaultLightRig());
    m_levels->markSaved();
    m_saved = snapshot();
    refresh();
    if (!ok && error != nullptr) {
        *error = failure;
    }
    return ok;
}

void ProjectController::markUnmodified() {
    m_recovered = false;
    m_levels->markSaved();
    m_saved = snapshot();
    refresh();
}

void ProjectController::newProject() {
    if (!maybeSave([this] { newProject(); })) {
        return;
    }
    QString error;
    if (!replaceWithEmpty(&error)) {
        emit message(tr("No new project was started: %1").arg(error));
        return;
    }
    emit message(tr("New project"));
}

// ---- Open ----

void ProjectController::openWithDialog() {
    if (!maybeSave([this] { openWithDialog(); })) {
        return;
    }
    const QString start = m_path.isEmpty() ? recentFiles().value(0) : m_path;
    const QString folder = start.isEmpty()
                               ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                               : QFileInfo(start).absolutePath();
    const QString path = QFileDialog::getOpenFileName(m_window, tr("Open Project"), folder, openFilter());
    if (!path.isEmpty()) {
        open(path);
    }
}

void ProjectController::open(const QString& path) { startOpen({path}, QString()); }

void ProjectController::openRecovered(const QStringList& paths, const QString& name) {
    startOpen(paths, name);
}

void ProjectController::startOpen(const QStringList& paths, const QString& recoveredName) {
    const bool recovering = !recoveredName.isEmpty();
    const QString path = paths.value(0);
    //: The title of a scene recovered from an autosave after a crash; %1 its name
    const QString recoveredTitle = tr("%1 (recovered)").arg(recoveredName);
    const QString fileName = recovering ? recoveredTitle : QFileInfo(path).fileName();
    if (const QString busy = refusedBecause(); !busy.isEmpty()) {
        //: %1 file name, %2 why (a sentence)
        const QString text =
            tr("%1 was not opened: %2 Open it again when that has finished.").arg(fileName, busy);
        emit message(text);
        emit opened(false, text);
        return;
    }
    if (!recovering && !QFileInfo(path).isFile()) {
        showMissingFile(path);
        //: %1 the file's full path
        const QString text = tr("Cumadh cannot find the file %1.").arg(QDir::toNativeSeparators(path));
        emit message(text);
        emit opened(false, text);
        return;
    }
    auto result = std::make_shared<io::ProjectReadResult>();
    auto newestError = std::make_shared<std::string>(); // why paths[0] did not read, if it did not
    std::vector<std::filesystem::path> files;
    for (const QString& each : paths) {
        files.push_back(toPath(each));
    }
    // The levels' memory budget (level_controller.h) bounds the open too, before anything
    // is built (M4 review B1).
    const MemoryBudget budget = m_levels->budget();
    m_job = BackgroundJob::start(
        m_window, tr("Open Project"), tr("Opening %1…").arg(fileName), true,
        [result, newestError, files, budget](JobProgress& progress) {
            io::ProjectControl control;
            control.cancel = &progress.cancel;
            control.progress = progress.report;
            control.budget = budget;
            for (const std::filesystem::path& file : files) {
                *result = io::loadProject(file, control);
                if (result->ok() || result->cancelled) {
                    return;
                }
                if (newestError->empty()) {
                    *newestError = result->error;
                }
            }
            if (!newestError->empty()) {
                result->error = *newestError; // none read: say why the newest did not
            }
        },
        [this, result, newestError, path, fileName, recovering, recoveredTitle](const QString& thrown) {
            m_job = nullptr;
            if (!thrown.isEmpty() || !result->ok()) {
                const QString why = !thrown.isEmpty() ? thrown : QString::fromStdString(result->error);
                const bool cancelled = thrown.isEmpty() && result->cancelled;
                const QString text = cancelled ? tr("Opening %1 was cancelled.").arg(fileName)
                                               : tr("Could not open %1: %2").arg(fileName, why);
                if (!cancelled && !recovering) { // the recovery prompt has its own fallbacks
                    showOpenFailure(fileName, why);
                }
                emit message(text);
                emit opened(false, text);
                refresh();
                return;
            }
            io::ProjectLoad& project = *result->project;
            m_replacing = true;
            QString failure;
            const bool shown =
                m_viewport->setScene(std::make_shared<Scene>(std::move(project.scene)), &failure);
            m_replacing = false;
            if (!shown) {
                const QString text = tr("Could not show %1: %2").arg(fileName, failure);
                emit message(text);
                emit opened(false, text);
                return;
            }
            for (std::size_t i = 0; i < project.settings.materials.size(); ++i) {
                if (project.settings.materials[i]) {
                    m_materials->setMaterialOf(i, *project.settings.materials[i]);
                }
            }
            m_lighting->setRig(project.settings.lights ? *project.settings.lights : defaultLightRig());
            // Every slot, the empty ones too: the bookmarks of the project that was open
            // stayed in the slots this file does not fill, and were saved into it (audit
            // 2026-11-25).
            m_viewport->setBookmarks(project.settings.bookmarks);
            if (project.settings.camera) {
                m_viewport->camera() = *project.settings.camera;
                m_viewport->notifyCameraChanged();
            }
            // The scene's paint is PaintController's (cleared by setScene above); it adopts
            // each object's loaded documents. A project whose paint cannot be shown is not
            // given its path, so Save cannot overwrite the file without the paint.
            const bool painted = std::any_of(project.paint.begin(), project.paint.end(),
                                             [](const auto& document) { return document != nullptr; });
            if (const QString lost = adoptPaint(project.paint); !lost.isEmpty()) {
                const QString text = tr("%1 was opened without its paint: %2").arg(fileName, lost);
                m_path.clear();
                m_recovered = recovering;
                m_untitledName = recovering ? recoveredTitle : QFileInfo(path).completeBaseName();
                m_levels->markSaved();
                m_saved = snapshot();
                refresh();
                emit message(text);
                emit opened(false, text);
                return;
            }
            // Paint shows only in lit shading: a painted project opens in it, as Mudbox shows
            // an object's paint whenever it has some (MUDBOX_PARITY §9, §10). The .cumadh keeps
            // no shading mode (QA 2026-10: a painted project reopened looking unpainted).
            if (painted) {
                m_lighting->setShading(render::ShadingMode::Lit);
            }
            // A recovered autosave has no file of its own: it stays unsaved, and Save asks
            // where to put it (ADR-028).
            m_recovered = recovering;
            if (recovering) {
                m_path.clear();
                m_untitledName = recoveredTitle;
            } else {
                setPath(path);
            }
            m_levels->markSaved(); // the new scene's (empty) history is the file's state
            m_saved = snapshot();
            refresh();
            //: %1 the scene's name ("head (recovered)") or file name
            QString text = recovering ? tr("Recovered %1. Save it to keep it.").arg(fileName)
                                      : tr("Opened %1").arg(fileName);
            if (!newestError->empty()) {
                //: %1 why the newest autosave could not be read (English, from the file reader)
                text += QStringLiteral(" ") +
                        tr("The newest autosave could not be read (%1), so an older one was recovered.")
                            .arg(QString::fromStdString(*newestError));
            }
            // An older file is upgraded in memory (ADR-028), and Save writes the current
            // format: said once, since an older Cumadh cannot open that (TD-057).
            if (!recovering && project.formatVersion < io::kProjectFormatVersion) {
                text += QStringLiteral(" ") + tr("It was made by an older version of Cumadh: saving it "
                                                 "writes the current format, which older versions "
                                                 "cannot open.");
            }
            for (const std::string& warning : project.warnings) {
                text += QStringLiteral(" ") + tr("Note: %1.").arg(QString::fromStdString(warning));
            }
            emit message(text);
            emit opened(true, text);
        });
    refresh();
}

void ProjectController::showOpenFailure(const QString& fileName, const QString& technical) {
    // Plain words first; the reader's own (English, technical) reason under Details. The
    // scene shown stays as it was. Window-modal but not blocking, so scripted runs go on.
    const bool memory = technical.contains(QStringLiteral("of memory"));
    auto* box = new QMessageBox(QMessageBox::Warning, tr("Could not open project"),
                                tr("%1 could not be opened.").arg(fileName), QMessageBox::Ok, m_window);
    box->setObjectName(QStringLiteral("project.openFailed"));
    box->setInformativeText(
        (memory ? tr("This computer does not have enough free memory for this project. Close other programs "
                     "and try again, or open it on a computer with more memory.")
                : tr("The file is damaged or incomplete (for example, cut short while it was being saved or "
                     "copied), or it is not a Cumadh project.")) +
        QStringLiteral(" ") + tr("The scene you had open has not changed."));
    box->setDetailedText(technical);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void ProjectController::showMissingFile(const QString& path) {
    const QString absolute = QFileInfo(path).absoluteFilePath();
    const bool listed = recentFiles().contains(absolute);
    auto* box = new QMessageBox(QMessageBox::Warning, tr("Could not open project"),
                                //: %1 the file's name
                                tr("Cumadh cannot find the file %1.").arg(QFileInfo(path).fileName()),
                                QMessageBox::NoButton, m_window);
    box->setObjectName(QStringLiteral("project.missingFile"));
    QString more = tr("It may have been moved, renamed or deleted, or be on a drive that is not connected.") +
                   QStringLiteral(" ") + tr("The scene you had open has not changed.");
    if (listed) {
        more += QStringLiteral(" ") + tr("Remove it from Open Recent?");
        QPushButton* remove = box->addButton(tr("&Remove from List"), QMessageBox::AcceptRole);
        remove->setObjectName(QStringLiteral("project.missingFile.remove"));
        box->addButton(tr("&Keep in List"), QMessageBox::RejectRole);
        box->setDefaultButton(remove);
        connect(remove, &QPushButton::clicked, this, [this, absolute] { removeRecent(absolute); });
    } else {
        box->addButton(QMessageBox::Ok);
    }
    box->setInformativeText(more);
    box->setDetailedText(QDir::toNativeSeparators(absolute));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open(); // window-modal but not blocking, as showOpenFailure
}

// ---- Save ----

bool ProjectController::save() {
    if (m_path.isEmpty()) {
        return saveAs();
    }
    saveTo(m_path);
    return true;
}

bool ProjectController::saveAs() {
    const QString folder = recentFiles().isEmpty()
                               ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                               : QFileInfo(recentFiles().value(0)).absolutePath();
    const QString start = m_path.isEmpty()
                              ? folder + QStringLiteral("/") + m_untitledName + QStringLiteral(".cumadh")
                              : withCurrentExtension(m_path);
    QString path = QFileDialog::getSaveFileName(m_window, tr("Save Project As"), start, saveFilter());
    if (path.isEmpty()) {
        return false;
    }
    path = withCurrentExtension(path); // a typed "x.cre" saves "x.cumadh", not "x.cre.cumadh"
    if (!path.endsWith(QStringLiteral(".cumadh"), Qt::CaseInsensitive)) {
        path += QStringLiteral(".cumadh");
    }
    saveTo(path);
    return true;
}

ProjectController::SaveRequest ProjectController::saveRequest() const {
    SaveRequest request;
    request.scene = m_viewport->sharedScene();
    request.save.scene = request.scene.get();
    const Saved state = snapshot();
    for (const Material& material : state.materials) {
        request.save.settings.materials.emplace_back(material);
    }
    request.save.settings.lights = state.lights;
    request.save.settings.camera = m_viewport->camera();
    request.save.settings.bookmarks = m_viewport->bookmarks();
    // The live paint documents, read under the mesh lock like the meshes.
    if (m_paint != nullptr) {
        PaintController::SceneDocuments paint = m_paint->sceneDocuments();
        request.save.paint = std::move(paint.documents);
        request.keep = std::move(paint.owner);
    }
    return request;
}

void ProjectController::saveTo(const QString& path) {
    const QString fileName = QFileInfo(path).fileName();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    QString busy = refusedBecause();
    if (busy.isEmpty() && scene == nullptr) {
        busy = tr("There is no scene to save.");
    }
    if (!busy.isEmpty()) {
        //: %1 file name, %2 why (a sentence)
        const QString text = tr("%1 was not saved: %2").arg(fileName, busy);
        emit message(text);
        emit saved(false, text);
        return;
    }
    // Everything but the meshes is copied now, on the UI thread; the meshes are read on
    // the worker under the mesh lock, while the progress dialog keeps the window idle.
    const Saved state = snapshot();
    // The scene, its settings and the live paint documents (kept alive by the request).
    auto request = std::make_shared<SaveRequest>(saveRequest());
    auto result = std::make_shared<io::ProjectSaveResult>();
    const std::shared_ptr<std::timed_mutex> lock = m_viewport->sharedMeshLock();
    const std::filesystem::path file = toPath(path);
    m_job = BackgroundJob::start(
        m_window, tr("Save Project"), tr("Saving %1…").arg(fileName), true,
        [request, result, file, lock](JobProgress& progress) {
            io::ProjectControl control;
            control.cancel = &progress.cancel;
            control.progress = progress.report;
            const std::scoped_lock held(*lock);
            *result = io::saveProject(file, request->save, control);
        },
        [this, result, path, fileName, state](const QString& failure) {
            m_job = nullptr;
            if (!failure.isEmpty()) {
                *result = io::ProjectSaveResult{failure.toStdString(), false};
            }
            QString text;
            if (result->ok()) {
                setPath(path);
                m_recovered = false;
                m_levels->markSaved();
                m_saved = state;
                text = tr("Saved %1").arg(fileName);
            } else {
                text = result->cancelled
                           ? tr("Saving %1 was cancelled; the file is unchanged.").arg(fileName)
                           : tr("Could not save %1: %2").arg(fileName, QString::fromStdString(result->error));
            }
            refresh();
            emit message(text);
            emit saved(result->ok(), text);
        });
    refresh();
}

bool ProjectController::maybeSave(std::function<void()> then) {
    // Scripted runs never stop at a question (QStandardPaths' test mode is the smoke tests').
    if (!isModified() || QStandardPaths::isTestModeEnabled()) {
        return true;
    }
    QMessageBox box(QMessageBox::Warning, tr("Unsaved Changes"),
                    tr("Save the changes to %1 first?")
                        .arg(m_path.isEmpty() ? m_untitledName : QFileInfo(m_path).fileName()),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, m_window);
    box.setDefaultButton(QMessageBox::Save);
    box.button(QMessageBox::Discard)->setText(tr("&Don't Save"));
    box.setInformativeText(tr("Changes that are not saved are lost."));
    const int choice = box.exec();
    if (choice == QMessageBox::Discard) {
        return true;
    }
    if (choice != QMessageBox::Save) {
        return false;
    }
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(this, &ProjectController::saved, this, [connection, then](bool ok) {
        disconnect(*connection);
        if (ok && then) {
            then();
        }
    });
    if (!save()) {
        disconnect(*connection);
    }
    return false;
}

// ---- Recent files ----

QStringList ProjectController::recentFiles() const { return appSettings().value(kRecentKey).toStringList(); }

void ProjectController::addRecent(const QString& path) {
    QStringList files = recentFiles();
    const QString absolute = QFileInfo(path).absoluteFilePath();
    files.removeAll(absolute);
    files.prepend(absolute);
    while (files.size() > kRecentFiles) {
        files.removeLast();
    }
    appSettings().setValue(kRecentKey, files);
}

void ProjectController::removeRecent(const QString& path) {
    QStringList files = recentFiles();
    files.removeAll(path);
    appSettings().setValue(kRecentKey, files);
}

void ProjectController::clearRecentFiles() { appSettings().remove(kRecentKey); }

void ProjectController::fillRecentMenu(QMenu* menu) {
    menu->clear();
    const QStringList files = recentFiles();
    for (int i = 0; i < files.size(); ++i) {
        const QString path = files[i];
        // "&1 head.cumadh": the digit is the item's mnemonic (10 is "1&0").
        const QString number = i < 9 ? QStringLiteral("&%1").arg(i + 1) : QStringLiteral("1&0");
        QAction* action = menu->addAction(QStringLiteral("%1 %2").arg(number, QFileInfo(path).fileName()));
        action->setStatusTip(path);
        action->setToolTip(path);
        connect(action, &QAction::triggered, this, [this, path] {
            if (maybeSave([this, path] { open(path); })) {
                open(path);
            }
        });
    }
    if (files.isEmpty()) {
        menu->addAction(tr("No Recent Projects"))->setEnabled(false);
    }
    menu->addSeparator();
    QAction* clear = menu->addAction(tr("&Clear Recent Projects"));
    clear->setEnabled(!files.isEmpty());
    connect(clear, &QAction::triggered, this, &ProjectController::clearRecentFiles);
}

QString ProjectController::adoptPaint(std::vector<std::unique_ptr<paint::PaintDocument>>& documents) {
    for (std::size_t i = 0; i < documents.size(); ++i) {
        if (!documents[i]) {
            continue;
        }
        if (m_paint == nullptr) {
            return tr("there is no paint support to give it to.");
        }
        QString error;
        if (!m_paint->adoptDocument(i, std::move(*documents[i]), &error)) {
            return error;
        }
    }
    return {};
}

void ProjectController::shutDown() {
    if (m_job != nullptr) {
        m_job->cancelAndWait();
        m_job = nullptr;
    }
}

} // namespace cumadh::app
