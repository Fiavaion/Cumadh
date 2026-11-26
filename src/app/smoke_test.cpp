#include "app/smoke_test.h"

#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"

#include <QCoreApplication>
#include <QPoint>
#include <QVulkanInstance>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <set>

namespace cumadh::app {
namespace {

using render::kBackgroundColor;
using render::Rgb8;

constexpr int kFramesPerPhase = 3;   // let the swapchain settle before reading back
constexpr int kTimeoutMs = 120'000;  // software rasterisers under xvfb can be slow
constexpr int kFpsFrames = 100;      // frames timed after the checks (--smoke-render)
constexpr int kExactTolerance = 1;   // rounding in the float -> 8-bit conversion
constexpr int kDifferentAtLeast = 4; // "visibly different" in some channel

int channelDifference(Rgb8 a, Rgb8 b) {
    return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
}

bool isBackground(Rgb8 c) { return channelDifference(c, kBackgroundColor) <= kExactTolerance; }

QString describe(QPoint p, Rgb8 c) {
    return QStringLiteral("pixel (%1,%2) is rgb(%3,%4,%5)").arg(p.x()).arg(p.y()).arg(c.r).arg(c.g).arg(c.b);
}

struct Corners {
    QPoint topLeft, topRight, bottomLeft, bottomRight;
};

// Points 5 % in from each corner.
Corners cornersOf(const ReadbackImage& image) {
    const int x0 = image.width / 20;
    const int y0 = image.height / 20;
    const int x1 = image.width - 1 - x0;
    const int y1 = image.height - 1 - y0;
    return {{x0, y0}, {x1, y0}, {x0, y1}, {x1, y1}};
}

QString requireBackground(const ReadbackImage& image, std::initializer_list<QPoint> points) {
    for (const QPoint& p : points) {
        const Rgb8 c = image.at(p.x(), p.y());
        if (!isBackground(c)) {
            return describe(p, c) + QStringLiteral(", expected the background rgb(%1,%2,%3)")
                                        .arg(kBackgroundColor.r)
                                        .arg(kBackgroundColor.g)
                                        .arg(kBackgroundColor.b);
        }
    }
    return {};
}

} // namespace

void reportSmokeResult(SmokeResult result, const QString& message) {
    const QByteArray text = message.toUtf8();
    std::printf("cumadh --smoke: %s (exit %d)\n", text.constData(), static_cast<int>(result));
    std::fflush(stdout);
    if (result == SmokeResult::Pass) {
        spdlog::info("Smoke test passed: {}", text.constData());
    } else {
        spdlog::error("Smoke test failed: {}", text.constData());
    }
}

SmokeTest::SmokeTest(VulkanViewport* viewport, SmokeMode mode) : m_viewport(viewport), m_mode(mode) {
    render::DisplayOptions nothing;
    nothing.wireframe = false;
    nothing.grid = false;
    nothing.groundPlane = false;
    render::DisplayOptions wireframe = nothing;
    wireframe.wireframe = true;
    render::DisplayOptions ground = nothing;
    ground.grid = true;
    ground.groundPlane = true;
    if (mode == SmokeMode::Clear) {
        m_phases = {{"clear", nothing}};
    } else {
        m_phases = {{"matcap", nothing}, {"wireframe", wireframe}, {"grid and ground", ground}};
    }

    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        finish(SmokeResult::Timeout,
               QStringLiteral("FAIL, timed out after %1 ms in phase '%2' (%3 frames presented)")
                   .arg(kTimeoutMs)
                   .arg(QString::fromUtf8(m_phases[m_phase].name))
                   .arg(m_viewport->framesPresented()));
    });
    connect(m_viewport, &VulkanViewport::framePresented, this, &SmokeTest::onFramePresented);
    connect(m_viewport, &VulkanViewport::renderError, this, [this](const QString& message) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, renderer: %1").arg(message));
    });
}

void SmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    startPhase(0);
}

void SmokeTest::startPhase(std::size_t index) {
    m_phase = index;
    m_framesInPhase = 0;
    m_readbackRequested = false;
    m_viewport->setDisplayOptions(m_phases[index].options); // also requests a frame
}

void SmokeTest::onFramePresented() {
    if (m_finished || m_checkScheduled) {
        return;
    }
    if (m_fpsFrames >= 0) { // timing, after every check has passed
        if (++m_fpsFrames == kFpsFrames) {
            const double seconds = static_cast<double>(m_fpsTimer.nsecsElapsed()) / 1e9;
            finish(SmokeResult::Pass,
                   m_passMessage + QStringLiteral(", %1 fps over %2 frames (vsync may cap it)")
                                       .arg(kFpsFrames / seconds, 0, 'f', 1)
                                       .arg(kFpsFrames));
            return;
        }
        m_viewport->requestUpdate();
        return;
    }
    if (m_readbackRequested && m_viewport->readbackRecorded()) {
        // The frame that carried the copy has been submitted. Check it from the event
        // loop, not from inside the renderer callback that emitted this signal.
        m_checkScheduled = true;
        QTimer::singleShot(0, this, &SmokeTest::checkPresentedImage);
        return;
    }
    if (++m_framesInPhase >= kFramesPerPhase && !m_readbackRequested) {
        if (!m_viewport->supportsGrab()) {
            finish(SmokeResult::ReadbackUnsupported,
                   QStringLiteral("FAIL, the swapchain does not allow copying images back"));
            return;
        }
        m_viewport->requestReadback(); // recorded into the next frame
        m_readbackRequested = true;
    }
    m_viewport->requestUpdate(); // keep rendering until the check
}

void SmokeTest::checkPresentedImage() {
    m_checkScheduled = false;
    const VkPhysicalDeviceProperties* props = m_viewport->physicalDeviceProperties();
    if (props->apiVersion < VK_API_VERSION_1_3) {
        finish(SmokeResult::VulkanTooOld, QStringLiteral("FAIL, %1 supports Vulkan %2.%3; Cumadh needs 1.3")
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

    QString failure;
    if (m_mode == SmokeMode::Clear) {
        failure = checkClear(image);
    } else if (m_phase == 0) {
        failure = checkMatcap(image);
        m_matcapFrame = image.pixels;
    } else if (m_phase == 1) {
        failure = checkWireframe(image);
    } else {
        failure = checkGround(image);
    }
    if (!failure.isEmpty()) {
        finish(SmokeResult::WrongColour,
               QStringLiteral("FAIL, %1: %2").arg(QString::fromUtf8(m_phases[m_phase].name), failure));
        return;
    }
    if (validationErrorCount() > 0) {
        finish(SmokeResult::ValidationErrors,
               QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s); see the log")
                   .arg(validationErrorCount()));
        return;
    }
    if (m_phase + 1 < m_phases.size()) {
        startPhase(m_phase + 1);
        return;
    }

    const bool validation = m_viewport->vulkanInstance()->layers().contains("VK_LAYER_KHRONOS_validation");
    m_passMessage =
        QStringLiteral("PASS, %1 frames presented on %2 (Vulkan %3.%4), %5x%6 image in format %7, "
                       "checked: %8; validation layer %9")
            .arg(m_viewport->framesPresented())
            .arg(QString::fromUtf8(props->deviceName))
            .arg(VK_API_VERSION_MAJOR(props->apiVersion))
            .arg(VK_API_VERSION_MINOR(props->apiVersion))
            .arg(image.width)
            .arg(image.height)
            .arg(static_cast<int>(m_viewport->colorFormat()))
            .arg(m_mode == SmokeMode::Clear ? QStringLiteral("background everywhere")
                                            : QStringLiteral("matcap, wireframe, grid and ground"))
            .arg(validation ? QStringLiteral("on, 0 errors") : QStringLiteral("not installed"));
    if (m_mode == SmokeMode::Clear) {
        finish(SmokeResult::Pass, m_passMessage);
        return;
    }
    // Time frames of the mesh alone (the PRD's fps target is for matcap mode).
    m_viewport->setDisplayOptions(m_phases[0].options);
    m_fpsFrames = 0;
    m_fpsTimer.start();
}

QString SmokeTest::checkClear(const ReadbackImage& image) const {
    const Corners c = cornersOf(image);
    return requireBackground(image, {QPoint(image.width / 2, image.height / 2), c.topLeft, c.topRight,
                                     c.bottomLeft, c.bottomRight});
}

QString SmokeTest::checkMatcap(const ReadbackImage& image) const {
    const QPoint centre(image.width / 2, image.height / 2);
    const Rgb8 centreColour = image.at(centre.x(), centre.y());
    if (channelDifference(centreColour, kBackgroundColor) < kDifferentAtLeast) {
        return describe(centre, centreColour) + QStringLiteral(": the mesh is not drawn at the centre");
    }
    const Corners c = cornersOf(image);
    if (const QString failure =
            requireBackground(image, {c.topLeft, c.topRight, c.bottomLeft, c.bottomRight});
        !failure.isEmpty()) {
        return failure + QStringLiteral(" (the framed mesh should not reach the corners)");
    }

    // Shading: along the centre row, the covered pixels should show many tones over a
    // clear range of brightness, not one flat colour.
    std::set<int> tones;
    int darkest = 255 * 3;
    int brightest = 0;
    for (int x = 0; x < image.width; ++x) {
        const Rgb8 p = image.at(x, centre.y());
        if (!isBackground(p)) {
            const int sum = p.r + p.g + p.b;
            tones.insert(sum);
            darkest = std::min(darkest, sum);
            brightest = std::max(brightest, sum);
        }
    }
    if (tones.size() < 16 || brightest - darkest < 60) {
        return QStringLiteral("the mesh looks unshaded: %1 tones, brightness range %2 along the centre row")
            .arg(tones.size())
            .arg(brightest - darkest);
    }
    return {};
}

QString SmokeTest::checkWireframe(const ReadbackImage& image) const {
    std::size_t covered = 0;
    std::size_t changed = 0;
    for (std::size_t i = 0; i < image.pixels.size() && i < m_matcapFrame.size(); ++i) {
        if (!isBackground(m_matcapFrame[i])) {
            ++covered;
            if (channelDifference(image.pixels[i], m_matcapFrame[i]) >= kDifferentAtLeast) {
                ++changed;
            }
        }
    }
    if (covered == 0 || changed * 100 < covered) {
        return QStringLiteral("only %1 of %2 mesh pixels changed when the wireframe was turned on")
            .arg(changed)
            .arg(covered);
    }
    const Corners c = cornersOf(image);
    return requireBackground(image, {c.topLeft, c.topRight});
}

QString SmokeTest::checkGround(const ReadbackImage& image) const {
    const Corners c = cornersOf(image);
    for (const QPoint& p : {c.bottomLeft, c.bottomRight}) {
        const Rgb8 colour = image.at(p.x(), p.y());
        if (channelDifference(colour, kBackgroundColor) < kDifferentAtLeast) {
            return describe(p, colour) + QStringLiteral(": the ground plane is not drawn below the mesh");
        }
    }
    // The grid is a backdrop: the mesh (centred on the origin, so half of it is below
    // y = 0) must look exactly as without the grid, never fogged by a plane through it.
    // Interior mesh pixels only (all four neighbours covered), so edge anti-aliasing,
    // which blends with whatever is behind, does not count.
    const auto covered = [this, &image](int x, int y) {
        return x >= 0 && y >= 0 && x < image.width && y < image.height &&
               !isBackground(m_matcapFrame[static_cast<std::size_t>(y) * image.width + x]);
    };
    std::size_t interior = 0;
    std::size_t changed = 0;
    for (int y = 0; y < image.height && m_matcapFrame.size() == image.pixels.size(); ++y) {
        for (int x = 0; x < image.width; ++x) {
            if (!covered(x, y) || !covered(x - 1, y) || !covered(x + 1, y) || !covered(x, y - 1) ||
                !covered(x, y + 1)) {
                continue;
            }
            ++interior;
            const std::size_t i = static_cast<std::size_t>(y) * image.width + x;
            if (channelDifference(image.pixels[i], m_matcapFrame[i]) >= kDifferentAtLeast) {
                ++changed;
            }
        }
    }
    if (interior == 0 || changed * 1000 > interior) {
        return QStringLiteral("%1 of %2 interior mesh pixels changed when the grid and ground were "
                              "turned on: the ground plane is drawn over the mesh")
            .arg(changed)
            .arg(interior);
    }
    return {};
}

void SmokeTest::finish(SmokeResult result, const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
