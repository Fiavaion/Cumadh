#include "app/smoke_test.h"

#include "app/viewport/vulkan_viewport.h"

#include <QCoreApplication>
#include <QPoint>

#include <spdlog/spdlog.h>

#include <cstdio>
#include <cstdlib>

namespace cre::app {
namespace {

constexpr int kFramesBeforeCheck = 5;
constexpr int kTimeoutMs = 30'000;   // software rasterisers under xvfb can be slow to start
constexpr int kChannelTolerance = 1; // allow for rounding in the float -> 8-bit conversion

bool channelMatches(uint8_t actual, uint8_t expected) {
    return std::abs(static_cast<int>(actual) - static_cast<int>(expected)) <= kChannelTolerance;
}

} // namespace

void reportSmokeResult(SmokeResult result, const QString& message) {
    const QByteArray text = message.toUtf8();
    std::printf("cre --smoke: %s (exit %d)\n", text.constData(), static_cast<int>(result));
    std::fflush(stdout);
    if (result == SmokeResult::Pass) {
        spdlog::info("Smoke test passed: {}", text.constData());
    } else {
        spdlog::error("Smoke test failed: {}", text.constData());
    }
}

SmokeTest::SmokeTest(VulkanViewport* viewport) : m_viewport(viewport) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout, QStringLiteral("FAIL, only %1 of %2 frames presented within %3 ms")
                                         .arg(m_viewport->framesPresented())
                                         .arg(kFramesBeforeCheck)
                                         .arg(kTimeoutMs));
    });
    connect(m_viewport, &VulkanViewport::framePresented, this, &SmokeTest::onFramePresented);
}

void SmokeTest::start() { m_watchdog.start(kTimeoutMs); }

void SmokeTest::onFramePresented(int totalFrames) {
    if (m_finished || m_checkScheduled) {
        return;
    }
    if (m_viewport->readbackRecorded()) {
        // The frame that carried the copy has been submitted. Check it from the event
        // loop, not from inside the renderer callback that emitted this signal.
        m_checkScheduled = true;
        QTimer::singleShot(0, this, &SmokeTest::checkPresentedImage);
        return;
    }
    if (totalFrames + 1 >= kFramesBeforeCheck) {
        if (!m_viewport->supportsGrab()) {
            finish(SmokeResult::ReadbackUnsupported,
                   QStringLiteral("FAIL, the swapchain does not allow copying images back"));
            return;
        }
        m_viewport->requestReadback(); // recorded into the next frame
    }
    m_viewport->requestUpdate(); // keep rendering until the check
}

void SmokeTest::checkPresentedImage() {
    const VkPhysicalDeviceProperties* props = m_viewport->physicalDeviceProperties();
    if (props->apiVersion < VK_API_VERSION_1_3) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, %1 supports Vulkan %2.%3; Cré needs 1.3")
                                              .arg(QString::fromUtf8(props->deviceName))
                                              .arg(VK_API_VERSION_MAJOR(props->apiVersion))
                                              .arg(VK_API_VERSION_MINOR(props->apiVersion)));
        return;
    }

    const ReadbackImage image = m_viewport->takeReadback();
    if (!image.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(image.error));
        return;
    }

    // The centre plus four points inset from the corners.
    const int w = image.width;
    const int h = image.height;
    const QPoint samples[] = {{w / 2, h / 2},
                              {w / 10, h / 10},
                              {w * 9 / 10, h / 10},
                              {w / 10, h * 9 / 10},
                              {w * 9 / 10, h * 9 / 10}};

    for (const QPoint& p : samples) {
        const Rgb8 c = image.at(p.x(), p.y());
        if (!channelMatches(c.r, kViewportClearColor.r) || !channelMatches(c.g, kViewportClearColor.g) ||
            !channelMatches(c.b, kViewportClearColor.b)) {
            finish(SmokeResult::WrongColour,
                   QStringLiteral("FAIL, pixel (%1,%2) is rgb(%3,%4,%5), expected rgb(%6,%7,%8)")
                       .arg(p.x())
                       .arg(p.y())
                       .arg(c.r)
                       .arg(c.g)
                       .arg(c.b)
                       .arg(kViewportClearColor.r)
                       .arg(kViewportClearColor.g)
                       .arg(kViewportClearColor.b));
            return;
        }
    }

    finish(SmokeResult::Pass,
           QStringLiteral("PASS, %1 frames presented on %2 (Vulkan %3.%4), %5x%6 image in format %7 "
                          "cleared to rgb(%8,%9,%10)")
               .arg(m_viewport->framesPresented())
               .arg(QString::fromUtf8(props->deviceName))
               .arg(VK_API_VERSION_MAJOR(props->apiVersion))
               .arg(VK_API_VERSION_MINOR(props->apiVersion))
               .arg(w)
               .arg(h)
               .arg(static_cast<int>(m_viewport->colorFormat()))
               .arg(kViewportClearColor.r)
               .arg(kViewportClearColor.g)
               .arg(kViewportClearColor.b));
}

void SmokeTest::finish(SmokeResult result, const QString& message) {
    m_finished = true;
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cre::app
