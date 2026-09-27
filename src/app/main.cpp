// Cré application entry point.

#include "app/main_window.h"
#include "app/smoke_test.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/log/log.h"
#include "platform/crash_handler.h"

#include <QApplication>
#include <QByteArray>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QStandardPaths>
#include <QVersionNumber>
#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <filesystem>
#include <memory>
#include <string>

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

// QString -> filesystem path without going through the process's narrow code page.
std::filesystem::path toPath(const QString& text) {
    const QByteArray utf8 = text.toUtf8();
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.constData()),
                                               static_cast<std::size_t>(utf8.size())));
}

bool createVulkanInstance(QVulkanInstance& instance) {
    // PRD D3: Vulkan 1.3. The device's own version is checked once it is chosen
    // (logged as a warning normally; --smoke fails on it).
    instance.setApiVersion(QVersionNumber(1, 3));
#ifndef NDEBUG
    // Debug builds use the Khronos validation layer when it is installed (Vulkan SDK).
    const QByteArray validation = "VK_LAYER_KHRONOS_validation";
    if (instance.supportedLayers().contains(validation)) {
        instance.setLayers({validation});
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

} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Cre")); // ASCII: used in file paths
    QApplication::setApplicationDisplayName(QStringLiteral("Cré"));
    QApplication::setApplicationVersion(QStringLiteral(CRE_VERSION));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Cré: free, open-source digital sculpting."));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption smokeOption(
        QStringLiteral("smoke"),
        QStringLiteral("Show the viewport, check that it presents frames cleared to the expected colour, "
                       "then exit. Exit code 0 means pass."));
    parser.addOption(smokeOption);
    parser.process(app);
    const bool smoke = parser.isSet(smokeOption);

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    cre::logging::init(toPath(dataDir) / "logs" / "cre.log");
    cre::platform::installCrashHandler();
    qInstallMessageHandler(&qtMessageToLog);
    spdlog::info("Cré {} starting{}", CRE_VERSION, smoke ? " in smoke-test mode" : "");

    QVulkanInstance vulkan; // must outlive every window that renders with it
    if (!createVulkanInstance(vulkan)) {
        if (smoke) {
            cre::app::reportSmokeResult(cre::app::SmokeResult::NoVulkan,
                                        QStringLiteral("FAIL, no Vulkan instance could be created"));
            return static_cast<int>(cre::app::SmokeResult::NoVulkan);
        }
        QMessageBox::critical(nullptr, QStringLiteral("Cré"),
                              QObject::tr("Cré could not start Vulkan. Please install or update the graphics "
                                          "driver; Cré needs a Vulkan-capable GPU."));
        return 1;
    }

    cre::app::MainWindow window(&vulkan);
    window.show();

    std::unique_ptr<cre::app::SmokeTest> smokeTest;
    if (smoke) {
        smokeTest = std::make_unique<cre::app::SmokeTest>(window.viewport());
        smokeTest->start();
    }

    const int exitCode = QApplication::exec();
    spdlog::info("Cré exiting with code {}", exitCode);
    cre::logging::flush();
    return exitCode;
}
