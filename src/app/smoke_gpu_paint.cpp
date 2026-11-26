#include "app/smoke_gpu_paint.h"

#include "app/main_window.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"

#include <QCoreApplication>
#include <QStringList>

#include <spdlog/spdlog.h>

namespace cumadh::app {
namespace {

// About 60 cases, each a CPU stroke and two GPU strokes with undo and redo: lavapipe
// takes minutes.
constexpr int kTimeoutMs = 1'200'000;

} // namespace

GpuPaintSmokeTest::GpuPaintSmokeTest(MainWindow* window) : m_window(window) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this,
            [this] { finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out")); });
    connect(m_window->viewport(), &VulkanViewport::framePresented, this,
            &GpuPaintSmokeTest::onFramePresented);
    connect(m_window->viewport(), &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
}

void GpuPaintSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->viewport()->requestUpdate();
}

void GpuPaintSmokeTest::onFramePresented() {
    if (m_started || m_finished) {
        return;
    }
    if (!m_window->viewport()->rendererRunning()) {
        m_window->viewport()->requestUpdate();
        return;
    }
    m_started = true;
    QTimer::singleShot(0, this, &GpuPaintSmokeTest::run);
}

void GpuPaintSmokeTest::run() {
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->gpuPainting()) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, this device does not paint on the GPU: %1")
                                              .arg(QString::fromStdString(viewport->gpuPaintingWhy())));
        return;
    }
    std::vector<GpuPaintCaseResult> results = runGpuPaintCases(*viewport);
    for (GpuPaintCaseResult& fallback : runGpuPaintFallbacks(*viewport)) {
        spdlog::info("GPU paint case '{}': {} {}", fallback.name.toStdString(),
                     fallback.failure.isEmpty() ? "pass" : "FAIL",
                     (fallback.failure.isEmpty() ? fallback.summary : fallback.failure).toStdString());
        results.push_back(std::move(fallback));
    }
    QStringList failures;
    for (const GpuPaintCaseResult& result : results) {
        if (!result.failure.isEmpty()) {
            failures << QStringLiteral("'%1': %2").arg(result.name, result.failure);
        }
    }
    if (validationErrorCount() > 0) {
        finish(SmokeResult::ValidationErrors,
               QStringLiteral("FAIL, %1 Vulkan validation errors").arg(validationErrorCount()));
        return;
    }
    if (!failures.isEmpty()) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, %1 of %2 GPU paint cases: %3")
                                             .arg(failures.size())
                                             .arg(results.size())
                                             .arg(failures.join(QStringLiteral("; "))));
        return;
    }
    finish(SmokeResult::Pass, QStringLiteral("PASS, %1 GPU paint cases on %2")
                                  .arg(results.size())
                                  .arg(QString::fromUtf8(viewport->physicalDeviceProperties()->deviceName)));
}

void GpuPaintSmokeTest::finish(SmokeResult result, const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
