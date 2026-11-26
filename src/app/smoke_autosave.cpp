#include "app/smoke_autosave.h"

#include "app/alpha_shelf.h"
#include "app/autosave_controller.h"
#include "app/brush_presets.h"
#include "app/hotkeys.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/preferences/app_preferences.h"
#include "app/project_controller.h"
#include "app/recovery_checks.h"
#include "app/recovery_dialog.h"
#include "app/smoke_project.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/scene/scene.h"
#include "platform/crash_handler.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QWindow>

// QWindowSystemInterface delivers the synthetic input at once (as smoke_concurrency.cpp).
#include <qpa/qwindowsysteminterface.h>

#include <cstdio>
#include <memory>

// Qt Test's input injection, exported by QtGui (see smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);

namespace cumadh::app {

namespace {

constexpr int kTickMs = 50;
constexpr int kStepTicks = 120'000 / kTickMs;
constexpr int kStrokes = 4;
const QString kWait = QStringLiteral("wait");

QString expectedPath() { return dataDirectory() + QStringLiteral("/expected.bin"); }

qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

} // namespace

AutosaveSmokeTest::AutosaveSmokeTest(MainWindow* window, Mode mode) : m_window(window), m_mode(mode) {
    m_timer.setInterval(kTickMs);
    connect(&m_timer, &QTimer::timeout, this, &AutosaveSmokeTest::tick);
}

void AutosaveSmokeTest::start() {
    // The ctest script starts this run through CMake's execute_process, which starts a
    // process hidden (STARTF_USESHOWWINDOW, SW_HIDE): Windows applies that to the first
    // ShowWindow, so the window never shows and the viewport never renders. Showing it a
    // second time is honoured (LESSON-TEST-040).
    m_window->hide();
    m_window->show();
    AutosaveController* autosave = m_window->autosave();
    if (autosave == nullptr) {
        finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, no session (give --profile)"));
        return;
    }
    connect(autosave, &AutosaveController::finished, this,
            [this](bool ok) { ok ? ++m_autosaves : ++m_failures; });
    connect(autosave, &AutosaveController::message, this,
            [this](const QString& text) { m_lastMessage = text; });
    connect(m_window->project(), &ProjectController::opened, this, [this](bool ok, const QString& text) {
        m_opened = ok ? 1 : 0;
        m_lastMessage = text;
    });
    if (m_mode == Mode::Crash) {
        QString error;
        if (!m_window->viewport()->setScene(std::make_shared<Scene>(makeRecoveryTestScene()), &error)) {
            finish(SmokeResult::ImportFailed,
                   QStringLiteral("FAIL, the scene could not be shown: %1").arg(error));
            return;
        }
        m_window->viewport()->frameAll();
        m_window->strokes()->setBrush(sculpt::BrushKind::Sculpt);
        m_window->strokes()->setSize(40.0f);
        autosave->setIntervalForTesting(200);
        buildCrashSteps();
    } else {
        buildRecoverSteps();
    }
    m_timer.start();
}

void AutosaveSmokeTest::stroke(int index) {
    QWindow* viewport = m_window->viewport();
    const QPointF centre(viewport->width() / 2.0, viewport->height() / 2.0 + 15.0 * (index - 1));
    const auto send = [&](QPointF at, Qt::MouseButtons state, Qt::MouseButton changed, QEvent::Type type) {
        qt_handleMouseEvent(viewport, at, viewport->mapToGlobal(at), state, changed, type, Qt::NoModifier,
                            m_timestamp);
        QWindowSystemInterface::flushWindowSystemEvents();
        m_timestamp += 5;
    };
    const QPointF from = centre - QPointF(50.0, 0.0);
    const QPointF to = centre + QPointF(50.0, 5.0);
    send(from, Qt::NoButton, Qt::NoButton, QEvent::MouseMove);
    send(from, Qt::LeftButton, Qt::LeftButton, QEvent::MouseButtonPress);
    constexpr int kSteps = 10;
    for (int i = 1; i <= kSteps; ++i) {
        send(from + (to - from) * (static_cast<double>(i) / kSteps), Qt::LeftButton, Qt::NoButton,
             QEvent::MouseMove);
    }
    send(to, Qt::NoButton, Qt::LeftButton, QEvent::MouseButtonRelease);
    ++m_strokes;
}

void AutosaveSmokeTest::buildCrashSteps() {
    VulkanViewport* viewport = m_window->viewport();
    AutosaveController* autosave = m_window->autosave();
    StrokeController* strokes = m_window->strokes();
    const QString autosaveRoot = QDir(dataDirectory()).filePath(QStringLiteral("autosave"));

    // Review F3: with --profile, every folder and file Cumadh keeps for the user is in the profile.
    m_steps.push_back(
        {QStringLiteral("every user folder and file is in the profile"), [] {},
         [this]() -> QString {
             if (!hasProfileDirectory()) {
                 return QStringLiteral("there is no profile");
             }
             const QString profile = QFileInfo(dataDirectory()).absoluteFilePath() + QLatin1Char('/');
             const QStringList locations{configDirectory(), HotkeyManager::filePath(),
                                         m_window->brushPresets()->folder(), m_window->stamps()->userFolder(),
                                         m_window->stencils()->userFolder()};
             QStringList outside;
             for (const QString& location : locations) {
                 if (!QFileInfo(location).absoluteFilePath().startsWith(profile)) {
                     outside << location;
                 }
             }
             return outside.isEmpty()
                        ? QString()
                        : QStringLiteral("outside the profile: %1").arg(outside.join(QStringLiteral(", ")));
         }});
    m_steps.push_back({QStringLiteral("nothing is autosaved without a change"),
                       [this] { m_quietUntil = now() + 1500; },
                       [=, this]() -> QString {
                           viewport->requestUpdate();
                           if (now() < m_quietUntil || viewport->framesPresented() < 2) {
                               return kWait;
                           }
                           return m_autosaves == 0 && m_failures == 0
                                      ? QString()
                                      : QStringLiteral("an autosave was taken of an unchanged scene");
                       }});
    m_steps.push_back(
        {QStringLiteral("a stroke is autosaved, leaving undo and the modified state alone"),
         [this] { stroke(1); },
         [=, this]() -> QString {
             if (m_failures > 0) {
                 return QStringLiteral("the autosave failed: %1").arg(m_lastMessage);
             }
             if (strokes->strokeInProgress() || m_autosaves == 0) {
                 return kWait;
             }
             const QString file = autosave->lastFile();
             if (!QFileInfo::exists(file) ||
                 !QFileInfo(file).absoluteFilePath().startsWith(QFileInfo(autosaveRoot).absoluteFilePath())) {
                 return QStringLiteral("the autosave %1 is not in %2").arg(file, autosaveRoot);
             }
             if (m_window->levels()->history().count() != 1 || m_window->levels()->history().isClean()) {
                 return QStringLiteral("the history changed with the autosave");
             }
             if (!m_window->project()->isModified() || !m_window->isWindowModified()) {
                 return QStringLiteral("the autosave cleared the modified state");
             }
             if (!m_lastMessage.startsWith(QStringLiteral("Autosaved"))) {
                 return QStringLiteral("the status bar said \"%1\"").arg(m_lastMessage);
             }
             std::printf("autosave: copy held the mesh lock %.2f ms, write %.1f ms\n", autosave->lastLockMs(),
                         autosave->lastWriteMs());
             return {};
         }});
    m_steps.push_back(
        {QStringLiteral("every stroke is autosaved and the last three are kept"), [] {},
         [=, this]() -> QString {
             if (m_failures > 0) {
                 return QStringLiteral("an autosave failed: %1").arg(m_lastMessage);
             }
             if (strokes->strokeInProgress() || m_autosaves < m_strokes) {
                 return kWait;
             }
             if (m_strokes < kStrokes) {
                 stroke(m_strokes + 1);
                 return kWait;
             }
             const QDir folder = QFileInfo(autosave->lastFile()).absoluteDir();
             const QStringList files =
                 folder.entryList({QStringLiteral("autosave-*.cumadh")}, QDir::Files, QDir::Name);
             if (files.size() != AutosaveController::kKeepPerScene ||
                 folder.filePath(files.last()) != autosave->lastFile()) {
                 return QStringLiteral("the folder holds %1").arg(files.join(QStringLiteral(", ")));
             }
             return {};
         }});
    // Review B1: a write's finish is a queued call; it must do nothing once shutDown() has
    // waited for the write and deleted its thread (it used to dereference the null thread).
    m_steps.push_back(
        {QStringLiteral("shutting autosave down while a finished write's signal is queued is safe"),
         [=, this] {
             autosave->setIntervalForTesting(0); // back to the preference's minutes: no timer autosave
             m_historyBefore = m_window->levels()->history().count();
             stroke(m_strokes + 1);
         },
         [=, this]() -> QString {
             if (strokes->strokeInProgress() || m_window->levels()->history().count() == m_historyBefore) {
                 return kWait;
             }
             const int written = m_autosaves;
             QString why;
             if (!autosave->autosaveNow(&why)) {
                 return QStringLiteral("no autosave started: %1").arg(why);
             }
             autosave->waitForWriteForTesting(); // the thread has ended; its finish is queued
             autosave->shutDown();
             QCoreApplication::processEvents(); // delivers the queued finish
             if (autosave->writing() || m_autosaves != written) {
                 return QStringLiteral("the write's finish was handled after the shutdown");
             }
             return {};
         }});
    m_steps.push_back(
        {QStringLiteral("crash"),
         [=, this] {
             QFile expected(expectedPath());
             if (!expected.open(QIODevice::WriteOnly) || expected.write(sceneBytes(*viewport->scene())) < 0) {
                 return; // the check below fails the step
             }
             expected.close();
             if (validationErrorCount() > 0) { // the run ends here, so check now
                 finish(SmokeResult::ValidationErrors,
                        QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                            .arg(validationErrorCount()));
                 return;
             }
             std::printf("cumadh --smoke-autosave: crashing on purpose after %d autosaves\n", m_autosaves);
             std::fflush(stdout);
             platform::crashForTest();
         },
         []() -> QString { return QStringLiteral("expected.bin could not be written"); }});
}

void AutosaveSmokeTest::buildRecoverSteps() {
    m_steps.push_back(
        {QStringLiteral("the recovery prompt is up and keyboard-operable"), [] {},
         [this]() -> QString {
             RecoveryDialog* dialog = m_window->recoveryDialog();
             if (dialog == nullptr || !dialog->isVisible()) {
                 return kWait;
             }
             if (dialog->candidates().size() != 1 ||
                 dialog->candidates().front().name != QStringLiteral("sphere")) {
                 return QStringLiteral("the prompt lists %1 copies").arg(dialog->candidates().size());
             }
             if (const QString problems = checkDialogKeyboard(dialog); !problems.isEmpty()) {
                 return problems;
             }
             m_folder = dialog->candidates().front().folder;
             return {};
         }});
    m_steps.push_back({QStringLiteral("Recover opens the copy as an unsaved scene, bit for bit"),
                       [this] { m_window->recoveryDialog()->choose(RecoveryDialog::Choice::Recover); },
                       [this]() -> QString {
                           if (m_opened < 0) {
                               return kWait;
                           }
                           if (m_opened == 0) {
                               return m_lastMessage;
                           }
                           ProjectController* project = m_window->project();
                           if (!m_window->windowTitle().contains(QStringLiteral("sphere (recovered)")) ||
                               !project->currentPath().isEmpty() || !project->isModified() ||
                               !m_window->isWindowModified()) {
                               return QStringLiteral("the title is \"%1\", the path \"%2\"")
                                   .arg(m_window->windowTitle(), project->currentPath());
                           }
                           QFile expected(expectedPath());
                           if (!expected.open(QIODevice::ReadOnly)) {
                               return QStringLiteral("there is no expected.bin from the first run");
                           }
                           const Scene* scene = m_window->viewport()->scene();
                           if (scene == nullptr || sceneBytes(*scene) != expected.readAll()) {
                               return QStringLiteral("the recovered scene differs from the one autosaved");
                           }
                           return {};
                       }});
    m_steps.push_back({QStringLiteral("the copy stays until the clean exit"), [] {},
                       [this]() -> QString {
                           return QFileInfo::exists(m_folder)
                                      ? QString()
                                      : QStringLiteral("the copy was deleted already");
                       }});
}

void AutosaveSmokeTest::tick() {
    if (m_step >= m_steps.size()) {
        if (validationErrorCount() > 0) {
            finish(SmokeResult::ValidationErrors,
                   QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                       .arg(validationErrorCount()));
            return;
        }
        finish(SmokeResult::Pass, QStringLiteral("PASS, %1 autosave steps").arg(m_steps.size()));
        return;
    }
    Step& step = m_steps[m_step];
    if (!m_acted) {
        m_acted = true;
        m_ticks = 0;
        step.act();
        return;
    }
    const QString result = step.check();
    if (result == kWait) {
        if (++m_ticks > kStepTicks) {
            finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step '%1'").arg(step.name));
        }
        return;
    }
    if (!result.isEmpty()) {
        finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, step '%1': %2").arg(step.name, result));
        return;
    }
    ++m_step;
    m_acted = false;
}

void AutosaveSmokeTest::finish(SmokeResult result, const QString& message) {
    m_timer.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
