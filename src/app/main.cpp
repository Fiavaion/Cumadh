// Cré application entry point.

#include "app/check_indicator.h"
#include "app/help/hotkey_sheet.h"
#include "app/help/tutorial_controller.h"
#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/preferences/app_preferences.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "app/recovery.h"
#include "app/recovery_checks.h"
#include "app/recovery_cli.h"
#include "app/smoke_cli.h"
#include "app/smoke_runs.h"
#include "app/smoke_test.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "app/window_placement.h"
#include "bake/tangent_space.h"
#include "core/log/log.h"
#include "core/mesh/tangents.h"
#include "platform/crash_handler.h"
#include "platform/tablet_api.h"
#include "platform/vulkan_environment.h"

#include <QApplication>
#include <QByteArray>
#include <QCommandLineParser>
#include <QLocale>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTranslator>
#include <QVersionNumber>
#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <cstdio>
#include <memory>
#include <optional>

namespace {

// Routes Qt's own diagnostics (qDebug, qWarning, ...) into the same log.
void qtMessageToLog(QtMsgType type, const QMessageLogContext&, const QString& message) {
    const QByteArray text = message.toUtf8();
    switch (type) {
    case QtDebugMsg: spdlog::debug("[Qt] {}", text.constData()); break;
    case QtInfoMsg: spdlog::info("[Qt] {}", text.constData()); break;
    case QtWarningMsg: spdlog::warn("[Qt] {}", text.constData()); break;
    case QtCriticalMsg: spdlog::error("[Qt] {}", text.constData()); break;
    case QtFatalMsg:
        spdlog::critical("[Qt] {}", text.constData());
        cre::logging::flush();
        break;
    }
}

bool createVulkanInstance(QVulkanInstance& instance) {
    // PRD D3: Vulkan 1.3. The device's own version is checked once it is chosen.
    instance.setApiVersion(QVersionNumber(1, 3));
#ifndef NDEBUG
    // Debug builds use the Khronos validation layer when it is installed (Vulkan SDK).
    const QByteArray validation = "VK_LAYER_KHRONOS_validation";
    if (instance.supportedLayers().contains(validation)) {
        instance.setLayers({validation});
        cre::app::installValidationErrorCounter(instance);
        spdlog::info("Vulkan validation layer enabled");
    }
#endif
    if (!instance.create()) {
        spdlog::error("Could not create a Vulkan instance (VkResult {})",
                      static_cast<int>(instance.errorCode()));
        return false;
    }
    return true;
}

// Loads the interface translation for `locale` (English and Irish ship with Cré,
// PRD §5), from the .qm files compiled into the binary under :/i18n.
// Without one for `locale`, the English one is loaded: the source strings are English, but
// their plural forms ("%n tile(s)" as "1 tile" and "2 tiles") come from cre_en.
void installTranslation(QTranslator& translator, const QLocale& locale) {
    const auto load = [&translator](const QLocale& which) {
        return translator.load(which, QStringLiteral("cre"), QStringLiteral("_"), QStringLiteral(":/i18n"));
    };
    if (load(locale)) {
        spdlog::info("Interface language: {}", translator.language().toStdString());
    } else {
        spdlog::info("No interface translation for {}; using English", locale.name().toStdString());
        if (!load(QLocale(QLocale::English))) {
            return;
        }
    }
    QApplication::installTranslator(&translator);
}

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    // The platform's style (or -style's) with Cré's check box indicators (check_indicator.h).
    QApplication::setStyle(new cre::app::CheckIndicatorStyle(QApplication::style()->name()));
    QApplication::setApplicationName(QStringLiteral("Cre")); // ASCII: used in file paths
    QApplication::setApplicationDisplayName(QStringLiteral("Cré"));
    QApplication::setApplicationVersion(QStringLiteral(CRE_VERSION));
    // The viewport's tangents are the bake's MikkTSpace (ADR-018): baked normal maps show
    // in the frames they were baked in.
    cre::setTangentGenerator(std::make_shared<cre::bake::MikkTangentGenerator>());

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QApplication::translate("main", "Cré: free, open-source digital sculpting."));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("file"),
        QApplication::translate("main", "A mesh file to import or a .cre project to open."),
        QStringLiteral("[file]"));
    const QCommandLineOption languageOption(
        QStringLiteral("language"),
        QApplication::translate("main",
                                "Interface language, e.g. 'ga' (Irish) or 'en'. Default: the system's."),
        QStringLiteral("code"));
    const cre::app::SmokeOptions smokeOptions; // smoke tests, benchmarks, the hotkey sheet
    smokeOptions.addTo(parser);
    parser.addOption(languageOption);
    const cre::app::RecoveryOptions recoveryOptions; // --profile and the autosave/crash tests
    recoveryOptions.addTo(parser);
    parser.process(app);
    const std::optional<cre::app::ScriptedRun> scripted =
        cre::app::readScriptedRun(smokeOptions, recoveryOptions, parser);
    if (!scripted) {
        return 2; // a usage error, printed
    }
    const cre::app::ScriptedRun& run = *scripted;
    const bool smoke = run.smoke;

    if (recoveryOptions.missingProfile(parser)) {
        std::fputs("cre: --crash-test, --recover-test and the autosave smoke tests need --profile <dir>\n",
                   stderr);
        return 2;
    }
    if (parser.isSet(recoveryOptions.profile)) {
        cre::app::setProfileDirectory(parser.value(recoveryOptions.profile));
    }
    if (smoke) {
        // Keep the user's hotkeys, preferences and log out of scripted runs, and the
        // runs' changes out of them: everything goes to Qt's separate test locations.
        QStandardPaths::setTestModeEnabled(true);
    }
    // Preferences > General's colour theme and length units (PRD M6); scripted runs read Qt's
    // test locations, so they start with the defaults (System, centimetres).
    cre::app::applyDisplayPreferences(cre::app::loadDisplayPreferences());
    const QString dataDir = cre::app::dataDirectory();
    cre::logging::init(cre::app::toPath(dataDir) / "logs" / "cre.log");
    cre::platform::installCrashHandler(cre::app::toPath(dataDir) / "crashes");
    qInstallMessageHandler(&qtMessageToLog);
    spdlog::info("Cré {} starting{}", CRE_VERSION, smoke ? " in smoke-test mode" : "");
    if (parser.isSet(recoveryOptions.crashTest) || parser.isSet(recoveryOptions.recoverTest)) {
        cre::app::RecoverySession session(dataDir); // headless (recovery_checks.h)
        return parser.isSet(recoveryOptions.crashTest) ? cre::app::runCrashTest(session)
                                                       : cre::app::runRecoverTest(session);
    }

    // The cheat sheet comes from the default bindings, which the main window registers; in
    // English (before any translation) and without Vulkan: the window is never shown.
    if (run.writeHotkeysDoc) {
        QVulkanInstance unused;
        cre::app::MainWindow window(&unused);
        QString error;
        if (!cre::app::writeHotkeySheet(*window.hotkeys(), parser.value(smokeOptions.writeHotkeysDoc),
                                        &error)) {
            std::fprintf(stderr, "cre --write-hotkeys-doc: %s\n", error.toUtf8().constData());
            return 1;
        }
        return 0;
    }

    QTranslator translator;
    installTranslation(translator, parser.isSet(languageOption) ? QLocale(parser.value(languageOption))
                                                                : QLocale::system());

    // Before any Vulkan call: MoltenVK must not compile the paint shaders with fast math.
    if (const char* set = cre::platform::prepareVulkanEnvironment(); *set != 0) {
        spdlog::info("Vulkan environment: {}", set);
    }
    QVulkanInstance vulkan; // must outlive every window that renders with it
    if (!createVulkanInstance(vulkan)) {
        if (smoke) {
            cre::app::reportSmokeResult(cre::app::SmokeResult::NoVulkan,
                                        QStringLiteral("FAIL, no Vulkan instance could be created"));
            return static_cast<int>(cre::app::SmokeResult::NoVulkan);
        }
        QMessageBox::critical(
            nullptr, QStringLiteral("Cré"),
            QApplication::translate("main", "Cré could not start Vulkan. Please install or update "
                                            "the graphics driver; Cré needs a Vulkan-capable GPU."));
        return 1;
    }

    // Preferences > Tablet (platform/tablet_api.h); scripted runs keep Qt's default.
    if (!smoke) {
        cre::platform::setTabletApi(cre::app::loadTabletApi());
    }
    // The session marker and autosave folders (ADR-028): every normal run, and the autosave
    // smoke tests; other scripted runs take none, so a crashed test never prompts another.
    std::unique_ptr<cre::app::RecoverySession> session;
    if (!smoke || run.autosaveSmoke) {
        session = std::make_unique<cre::app::RecoverySession>(dataDir);
    }
    cre::app::MainWindow window(&vulkan);
    window.paint()->setGpuPaintingAllowed(!parser.isSet(smokeOptions.paintCpu));
    if (parser.isSet(smokeOptions.paintGpuBudget)) {
        const QStringList parts = parser.value(smokeOptions.paintGpuBudget).split(QLatin1Char(':'));
        constexpr VkDeviceSize kMiB = VkDeviceSize{1} << 20;
        cre::render::PaintBudgetOverride budget;
        budget.budgetBytes = parts.value(0).toULongLong() * kMiB;
        budget.poolBytes = parts.value(1).toULongLong() * kMiB;
        window.viewport()->setPaintBudgetOverride(budget);
    }
    {
        // Frame pacing test switches (ADR-032).
        const QString mode = parser.value(smokeOptions.presentMode);
        cre::gpu::PresentPreference preference = cre::gpu::PresentPreference::Auto;
        if (mode == QStringLiteral("fifo")) {
            preference = cre::gpu::PresentPreference::Fifo;
        } else if (mode == QStringLiteral("mailbox")) {
            preference = cre::gpu::PresentPreference::Mailbox;
        } else if (mode == QStringLiteral("immediate")) {
            preference = cre::gpu::PresentPreference::Immediate;
        } else if (mode != QStringLiteral("auto")) {
            spdlog::warn("Unknown --present-mode {}; using auto", mode.toStdString());
        }
        window.viewport()->setPacingOverride(preference, parser.value(smokeOptions.paceHz).toDouble());
    }
    window.setTabletApiInUse(cre::platform::activeTabletApi());
    // On a screen (TD-072): scripted runs on the primary one; the app where the system puts it,
    // moved only when that is off every screen or when a screen it was on goes away.
    cre::app::keepOnScreen(&window, smoke ? cre::app::WindowPlacement::PrimaryScreen
                                          : cre::app::WindowPlacement::AsPlaced);
    window.show();
    if (session != nullptr) {
        window.startSession(session.get());
    }

    const QString meshPath = run.meshPath;
    // A .cre given on the command line (Explorer's open verb for the file type the Windows
    // installer registers, packaging/windows) is opened as a project, not imported; so is the
    // one --smoke-workflow-reopen checks, on this same path.
    if ((!smoke || run.smokeWorkflowReopen) &&
        meshPath.endsWith(QStringLiteral(".cre"), Qt::CaseInsensitive)) {
        window.project()->open(meshPath);
    } else if (!meshPath.isEmpty()) {
        QString error;
        if (!window.importMeshFile(meshPath, &error)) {
            if (smoke) {
                cre::app::reportSmokeResult(cre::app::SmokeResult::ImportFailed,
                                            QStringLiteral("FAIL, ") + error);
                return static_cast<int>(cre::app::SmokeResult::ImportFailed);
            }
            QMessageBox::warning(&window, QStringLiteral("Cré"), error);
        }
    }

    // First launch: the tutorial scene and panel; but not over the recovery prompt after a
    // crash (QA 2026-10), where it would replace the scene being recovered: it then starts at
    // the next launch, or from Help > Start Tutorial.
    if (!smoke && meshPath.isEmpty() && !window.recoveryPending()) {
        window.tutorial()->startIfFirstRun();
    }
    const std::unique_ptr<QObject> scriptedRun =
        cre::app::startScriptedRun(&window, run, smokeOptions, recoveryOptions, parser);

    const int exitCode = QApplication::exec();
    // The event loop may end without the window closing (a smoke test, the session
    // ending): join the stroke worker and level jobs now, while the log still runs and
    // before anything is destroyed (MainWindow::stopBackgroundWork).
    window.stopBackgroundWork();
    if (session != nullptr) {
        session->endCleanly(); // a clean exit: this session's autosaves and marker go
    }
    spdlog::info("Cré exiting with code {}", exitCode);
    cre::logging::flush();
    return exitCode;
}
