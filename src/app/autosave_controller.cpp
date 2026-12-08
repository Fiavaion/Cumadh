#include "app/autosave_controller.h"

#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/material_controller.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "app/recovery.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/math/run_catching.h"
#include "io/project/project_snapshot.h"
#include "platform/crash_handler.h"
#include "platform/process_memory.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocale>
#include <QThread>

#include <spdlog/spdlog.h>

#include <chrono>
#include <mutex>
#include <new>
#include <utility>

namespace cumadh::app {

namespace {

QString gigabytes(uint64_t bytes) {
    return QLocale().toString(static_cast<double>(bytes) / double(uint64_t{1} << 30), 'f', 1) +
           QStringLiteral(" GB");
}

} // namespace

// What the write thread needs and reports.
struct AutosaveController::Write {
    std::unique_ptr<io::ProjectSnapshot> snapshot;
    QString path;
    QString folder;
    QString name;
    uint64_t bytes = 0;
    double lockMs = 0.0;
    double writeMs = 0.0;
    io::ProjectSaveResult result;
    ThreadFailure failure;
};

AutosaveController::AutosaveController(QObject* parent, VulkanViewport* viewport, ProjectController* project,
                                       LevelController* levels, MaterialController* materials,
                                       LightingController* lighting, RecoverySession* session,
                                       std::function<QString()> refusal)
    : QObject(parent), m_viewport(viewport), m_project(project), m_session(session),
      m_refusal(std::move(refusal)) {
    connect(levels, &LevelController::historyChanged, this, &AutosaveController::changed);
    connect(materials, &MaterialController::changed, this, &AutosaveController::changed);
    connect(lighting, &LightingController::changed, this, &AutosaveController::changed);
    connect(viewport, &VulkanViewport::objectVisibilityChanged, this, &AutosaveController::changed);
    connect(viewport, &VulkanViewport::sceneChanged, this, &AutosaveController::sceneReplaced);
    connect(project, &ProjectController::saved, this, [this](bool ok) {
        if (ok) {
            // The file is newer than every autosave of the scene now.
            dropSceneAutosaves();
            m_changed = false;
        }
    });
    connect(&m_timer, &QTimer::timeout, this, &AutosaveController::tick);
    m_retry.setSingleShot(true);
    connect(&m_retry, &QTimer::timeout, this, &AutosaveController::tick);
}

AutosaveController::~AutosaveController() { shutDown(); }

void AutosaveController::setPreferences(const AutosavePreferences& preferences) {
    m_preferences = preferences;
    applyInterval();
}

void AutosaveController::setIntervalForTesting(int milliseconds) {
    m_testIntervalMs = milliseconds;
    applyInterval();
}

void AutosaveController::applyInterval() {
    m_retry.stop();
    if (m_stopped || m_session == nullptr || !m_session->active()) {
        m_timer.stop();
    } else if (m_testIntervalMs > 0) {
        m_timer.start(m_testIntervalMs);
    } else if (m_preferences.enabled) {
        m_timer.start(m_preferences.minutes * 60'000);
    } else {
        m_timer.stop();
    }
}

void AutosaveController::tick() {
    QString why;
    switch (attempt(&why)) {
    case Outcome::Started:
    case Outcome::NothingToDo: break;
    case Outcome::Busy: m_retry.start(m_testIntervalMs > 0 ? m_testIntervalMs : kRetryMs); break;
    case Outcome::Skipped: emit message(why); break;
    }
}

bool AutosaveController::autosaveNow(QString* why) { return attempt(why) == Outcome::Started; }

void AutosaveController::waitForWriteForTesting() {
    if (m_thread != nullptr) {
        m_thread->wait();
    }
}

AutosaveController::Outcome AutosaveController::attempt(QString* why) {
    const auto outcome = [why](Outcome result, const QString& text) {
        if (why != nullptr) {
            *why = text;
        }
        return result;
    };
    if (m_stopped || m_session == nullptr || !m_session->active() ||
        (!m_preferences.enabled && m_testIntervalMs == 0)) {
        return outcome(Outcome::NothingToDo, tr("Autosave is off."));
    }
    if (m_thread != nullptr) {
        return outcome(Outcome::Busy, tr("An autosave is still being written."));
    }
    if (!m_changed || !m_project->isModified()) {
        return outcome(Outcome::NothingToDo, tr("Nothing has changed since the last autosave."));
    }
    ProjectController::SaveRequest request = m_project->saveRequest();
    if (request.scene == nullptr || request.scene->objects.empty()) {
        return outcome(Outcome::NothingToDo, tr("There is nothing to autosave."));
    }
    if (const QString busy = m_refusal(); !busy.isEmpty()) {
        return outcome(Outcome::Busy, busy);
    }
    const uint64_t bytes = io::estimateSnapshotBytes(request.save);
    if (const std::optional<platform::SystemMemory> memory = platform::systemMemory();
        memory && bytes > memory->availableBytes / 2) {
        //: %1 and %2 amounts of memory such as "3.2 GB"
        return outcome(Outcome::Skipped,
                       tr("Autosave skipped: copying the scene needs about %1 of memory and "
                          "only %2 is free. Save the project to keep your work.")
                           .arg(gigabytes(bytes), gigabytes(memory->availableBytes)));
    }

    // The copy: on this (the UI) thread, so no stroke or command starts meanwhile, under the
    // mesh lock against the render thread (ADR-028).
    const std::shared_ptr<std::timed_mutex> lock = m_viewport->sharedMeshLock();
    std::unique_lock held(*lock, std::defer_lock);
    if (!held.try_lock_for(std::chrono::milliseconds(kLockWaitMs))) {
        return outcome(Outcome::Busy, tr("The scene is busy."));
    }
    QElapsedTimer timer;
    timer.start();
    std::unique_ptr<io::ProjectSnapshot> snapshot;
    try {
        snapshot = io::snapshotProject(request.save);
    } catch (const std::bad_alloc&) {
        held.unlock();
        return outcome(Outcome::Skipped,
                       tr("Autosave skipped: there was not enough memory to copy the scene. "
                          "Save the project to keep your work."));
    } catch (const io::SnapshotError& failure) {
        held.unlock();
        //: %1 why the scene could not be copied (English, from the copier)
        return outcome(Outcome::Skipped, tr("Autosave skipped: %1. Save the project to keep your work.")
                                             .arg(QString::fromStdString(failure.what())));
    }
    held.unlock();
    const double lockMs = static_cast<double>(timer.nsecsElapsed()) / 1e6;
    m_changed = false;

    // The scene's folder while its key stays; a new key (a new scene, or this one saved under
    // another name meanwhile) takes a free folder and the old one goes.
    const QString key = sceneKey(m_project->currentPath(), m_project->displayName());
    if (m_folder.isEmpty() || key != m_folderKey) {
        const QString name = freeSceneKey(m_session->sessionFolder(), key);
        dropSceneAutosaves();
        m_folder = m_session->sceneFolder(name);
        m_folderKey = key;
    }
    const QString folder = m_session->sceneFolder(QFileInfo(m_folder).fileName()); // made again if gone
    if (!writeSceneInfo(folder, m_project->displayName(), m_project->currentPath())) {
        // Recovery still offers the autosave, only without the scene's name and source.
        spdlog::warn("Autosave: the scene info file in {} could not be written", folder.toStdString());
    }

    m_write = std::make_shared<Write>();
    m_write->snapshot = std::move(snapshot);
    m_write->path = nextAutosavePath(folder);
    m_write->folder = folder;
    m_write->name = m_project->displayName();
    m_write->bytes = m_write->snapshot->bytes();
    m_write->lockMs = lockMs;
    std::shared_ptr<Write> write = m_write;
    std::shared_ptr<std::atomic<bool>> cancel = m_cancel;
    m_thread = QThread::create([write, cancel] {
        platform::prepareThreadForCrashes(); // a stack overflow here still gets a crash file (TD-045)
        write->failure = runCatching([&] {
            QElapsedTimer clock;
            clock.start();
            io::ProjectControl control;
            control.cancel = cancel.get();
            write->result = io::writeProjectSnapshot(toPath(write->path), *write->snapshot, control);
            write->writeMs = static_cast<double>(clock.nsecsElapsed()) / 1e6;
        });
        write->snapshot.reset(); // its memory goes back now, not on the UI thread
    });
    // The finish arrives as a queued call. shutDown() may have waited for this write and
    // deleted its thread before that call is delivered (disconnecting does not take back a
    // call already posted): the generation tells a stale call from the write in flight.
    const uint64_t generation = ++m_writeGeneration;
    connect(m_thread, &QThread::finished, this, [this, generation] {
        if (generation == m_writeGeneration && m_thread != nullptr) {
            writeFinished();
        }
    });
    m_thread->start(QThread::LowPriority);
    return outcome(Outcome::Started, QString());
}

void AutosaveController::writeFinished() {
    m_thread->deleteLater();
    m_thread = nullptr;
    const std::shared_ptr<Write> write = std::move(m_write);
    const bool ok = !write->failure.failed() && write->result.ok();
    if (ok) {
        m_lastFile = write->path;
        m_lastLockMs = write->lockMs;
        m_lastWriteMs = write->writeMs;
        pruneAutosaves(write->folder, kKeepPerScene);
        spdlog::info("Autosaved {}: copied {:.1f} MB in {:.1f} ms under the mesh lock, written in {:.1f} ms",
                     write->path.toStdString(), static_cast<double>(write->bytes) / 1e6, write->lockMs,
                     write->writeMs);
        //: %1 the scene's name, %2 a time of day
        emit message(tr("Autosaved %1 at %2")
                         .arg(write->name, QLocale().toString(QTime::currentTime(), QLocale::ShortFormat)));
    } else {
        m_changed = true; // try again at the next tick
        const QString reason = write->failure.failed() ? QString::fromStdString(write->failure.describe())
                                                       : QString::fromStdString(write->result.error);
        spdlog::warn("Autosave of {} failed: {}", write->path.toStdString(), reason.toStdString());
        if (!write->result.cancelled) {
            //: %1 the scene's name, %2 why (English, from the file writer)
            emit message(tr("Autosave of %1 failed (%2); Cumadh will try again.").arg(write->name, reason));
        }
    }
    for (const QString& folder : std::exchange(m_pendingRemoval, {})) {
        removeSceneFolder(folder);
    }
    emit finished(ok, write->path);
}

void AutosaveController::sceneReplaced() {
    // The old scene was saved, or its changes given up when asked: its autosaves go.
    dropSceneAutosaves();
    m_changed = false;
}

void AutosaveController::dropSceneAutosaves() {
    if (m_folder.isEmpty()) {
        return;
    }
    if (m_thread != nullptr) {
        m_pendingRemoval << m_folder; // the write in flight may still be creating its file
    } else {
        removeSceneFolder(m_folder);
    }
    m_folder.clear();
}

void AutosaveController::shutDown() {
    m_stopped = true;
    m_timer.stop();
    m_retry.stop();
    ++m_writeGeneration; // a finish still queued for the write below is stale now
    if (m_thread != nullptr) {
        disconnect(m_thread, nullptr, this, nullptr);
        *m_cancel = true;
        m_thread->wait();
        delete m_thread;
        m_thread = nullptr;
        m_write.reset();
    }
}

} // namespace cumadh::app
