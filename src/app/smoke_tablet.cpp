#include "app/smoke_tablet.h"

#include "app/hotkeys.h"
#include "app/main_window.h"
#include "app/pressure_graph.h"
#include "app/tablet_dock.h"
#include "app/viewport/pointer_input.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "platform/tablet_api.h"

#include <QAccessible>
#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QKeySequence>
#include <QLocale>
#include <QPixmap>
#include <QPointingDevice>

// QWindowSystemInterface is Qt's (semi-public, "qpa") entry point for platform input.
// It takes native (device) pixels, as platform plugins deliver them; QHighDpi converts.
#include <private/qhighdpiscaling_p.h>
#include <qpa/qwindowsysteminterface.h>

#include <spdlog/spdlog.h>

#include <cmath>

// Qt Test's input injection, exported by QtGui (see smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text = QString(),
                                    bool autorepeat = false, ushort count = 1);

namespace cumadh::app {
namespace {

constexpr int kTimeoutMs = 60'000;
constexpr quint64 kStepMs = 5; // 200 events per second
constexpr float kPositionTolerance = 0.01f;
constexpr float kValueTolerance = 1e-4f;

QString describe(const input::PointerSample& s) {
    return QStringLiteral(
               "t=%1 pos=(%2, %3) pressure=%4 tilt=(%5, %6) rotation=%7 kind=%8 device=%9 phase=%10")
        .arg(s.timeSeconds, 0, 'f', 3)
        .arg(s.position.x)
        .arg(s.position.y)
        .arg(s.pressure)
        .arg(s.tiltX)
        .arg(s.tiltY)
        .arg(s.rotation)
        .arg(static_cast<int>(s.kind))
        .arg(static_cast<int>(s.device))
        .arg(static_cast<int>(s.phase));
}

bool matches(const input::PointerSample& a, const input::PointerSample& b) {
    const auto within = [](float x, float y, float tolerance) { return std::fabs(x - y) <= tolerance; };
    return std::fabs(a.timeSeconds - b.timeSeconds) < 1e-6 &&
           within(a.position.x, b.position.x, kPositionTolerance) &&
           within(a.position.y, b.position.y, kPositionTolerance) &&
           within(a.pressure, b.pressure, kValueTolerance) && within(a.tiltX, b.tiltX, kValueTolerance) &&
           within(a.tiltY, b.tiltY, kValueTolerance) && within(a.rotation, b.rotation, kValueTolerance) &&
           a.kind == b.kind && a.device == b.device && a.phase == b.phase && a.buttons == b.buttons;
}

std::unique_ptr<QPointingDevice> makeStylus(const QString& name, QPointingDevice::PointerType type) {
    const QInputDevice::Capabilities caps =
        QInputDevice::Capability::Position | QInputDevice::Capability::Pressure |
        QInputDevice::Capability::XTilt | QInputDevice::Capability::YTilt |
        QInputDevice::Capability::Rotation;
    // Pen and eraser are two ends of one stylus: same unique id, different pointer type.
    auto device =
        std::make_unique<QPointingDevice>(name, 0x7e57, QInputDevice::DeviceType::Stylus, type, caps, 1, 3,
                                          QString(), QPointingDeviceUniqueId::fromNumericId(42));
    QWindowSystemInterface::registerInputDevice(device.get());
    return device;
}

} // namespace

TabletSmokeTest::TabletSmokeTest(MainWindow* window, const QString& outputDirectory)
    : m_window(window), m_outputDirectory(outputDirectory) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this,
            [this] { finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out")); });
    if (!m_outputDirectory.isEmpty()) {
        QDir().mkpath(m_outputDirectory);
    }
}

TabletSmokeTest::~TabletSmokeTest() = default;

void TabletSmokeTest::start() {
    m_watchdog.start(kTimeoutMs);
    m_window->activateWindow();
    m_window->viewport()->requestActivate();
    // Input goes to the viewport once it is on screen: after its first frame.
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, [this](int frames) {
        if (frames < 3) {
            m_window->viewport()->requestUpdate(); // frames are drawn only on request
        } else if (frames == 3) {
            QTimer::singleShot(0, this, &TabletSmokeTest::run);
        }
    });
    m_window->viewport()->requestUpdate();
}

QString TabletSmokeTest::openPanelWithHotkey() {
    QAction* toggle = m_window->hotkeys()->action(QStringLiteral("window.tabletDiagnostics"));
    if (toggle == nullptr) {
        return QStringLiteral("no window.tabletDiagnostics action is registered");
    }
    const QKeySequence shortcut = toggle->shortcut();
    if (shortcut.isEmpty()) {
        return QStringLiteral("Tablet Diagnostics has no hotkey");
    }
    const QKeyCombination combination = shortcut[0];
    if (QWindow* focus = QGuiApplication::focusWindow()) {
        qt_handleKeyEvent(focus, QEvent::KeyPress, combination.key(), combination.keyboardModifiers());
        qt_handleKeyEvent(focus, QEvent::KeyRelease, combination.key(), combination.keyboardModifiers());
    }
    if (!m_window->tabletDock()->isVisible()) {
        // The window is not active (a background process on Windows), so shortcuts
        // cannot fire: trigger the action the hotkey is bound to.
        m_directTrigger = true;
        toggle->trigger();
    }
    QCoreApplication::processEvents();
    return m_window->tabletDock()->isVisible() ? QString()
                                               : QStringLiteral("the Tablet Diagnostics panel did not open");
}

void TabletSmokeTest::sendTablet(const QPointingDevice* device, Qt::MouseButtons buttons, QPointF at,
                                 double pressure, double tiltX, double tiltY, double rotation,
                                 input::PointerPhase phase, input::PointerKind kind) {
    QWindow* window = m_window->viewport();
    QWindowSystemInterface::handleTabletEvent(
        window, static_cast<ulong>(m_timestamp), device, QHighDpi::toNativeLocalPosition(at, window),
        QHighDpi::toNativeGlobalPosition(window->mapToGlobal(at), window), buttons, pressure, tiltX, tiltY,
        0.0, rotation, 0);
    QWindowSystemInterface::flushWindowSystemEvents();

    input::PointerSample expected;
    expected.timeSeconds = static_cast<double>(m_timestamp) / 1000.0;
    expected.position = {static_cast<float>(at.x()), static_cast<float>(at.y())};
    expected.pressure = input::clampPressure(static_cast<float>(pressure));
    expected.tiltX = static_cast<float>(tiltX);
    expected.tiltY = static_cast<float>(tiltY);
    expected.rotation = static_cast<float>(rotation);
    expected.kind = kind;
    expected.device = input::PointerDevice::Stylus;
    expected.phase = phase;
    expected.buttons = static_cast<uint8_t>(buttons.toInt());
    m_expected.push_back(expected);
    m_timestamp += kStepMs;
}

void TabletSmokeTest::sendMouse(QEvent::Type type, Qt::MouseButtons buttons, Qt::MouseButton button,
                                QPointF at, input::PointerPhase phase) {
    QWindow* window = m_window->viewport();
    qt_handleMouseEvent(window, at, window->mapToGlobal(at), buttons, button, type, Qt::NoModifier,
                        static_cast<int>(m_timestamp));
    m_expected.push_back(input::mouseSample(static_cast<double>(m_timestamp) / 1000.0,
                                            {static_cast<float>(at.x()), static_cast<float>(at.y())}, phase,
                                            static_cast<uint8_t>(buttons.toInt())));
    m_timestamp += kStepMs;
}

QString TabletSmokeTest::checkRecorded() const {
    const input::InputRecorder& recorder = m_window->pointerInput()->recorder();
    if (recorder.size() != m_expected.size()) {
        QStringList got;
        for (std::size_t i = 0; i < recorder.size(); ++i) {
            got << describe(recorder.at(i));
        }
        spdlog::error("Recorded samples:\n{}", got.join(QLatin1Char('\n')).toStdString());
        return QStringLiteral("%1 samples recorded, expected %2 (mouse events synthesized from the pen "
                              "recorded twice, or tablet events lost)")
            .arg(recorder.size())
            .arg(m_expected.size());
    }
    for (std::size_t i = 0; i < m_expected.size(); ++i) {
        if (!matches(recorder.at(i), m_expected[i])) {
            return QStringLiteral("sample %1 is {%2}, expected {%3}")
                .arg(i)
                .arg(describe(recorder.at(i)), describe(m_expected[i]));
        }
    }
    return QString();
}

QString TabletSmokeTest::checkPanel(const input::PointerSample& expected, const QString& step) {
    TabletDock* dock = m_window->tabletDock();
    dock->refresh();
    const QString pressure = QLocale().toString(expected.pressure, 'f', 3);
    if (dock->pressureText() != pressure) {
        return QStringLiteral("after %1 the panel shows pressure '%2', expected '%3'")
            .arg(step, dock->pressureText(), pressure);
    }
    return QString();
}

void TabletSmokeTest::run() {
    const QString panel = openPanelWithHotkey();
    if (!panel.isEmpty()) {
        finish(SmokeResult::WrongInput, QStringLiteral("FAIL, ") + panel);
        return;
    }
    m_window->pointerInput()->clear();
    m_pen = makeStylus(QStringLiteral("Cumadh test pen"), QPointingDevice::PointerType::Pen);
    m_eraser = makeStylus(QStringLiteral("Cumadh test pen"), QPointingDevice::PointerType::Eraser);

    // A pen stroke: hover in, touch down, press harder in a wave (including readings
    // above 1 and below 0, which must be clamped), tilt and turn the barrel, lift.
    using input::PointerKind;
    using input::PointerPhase;
    const QPointF origin(120.0, 140.0);
    sendTablet(m_pen.get(), Qt::NoButton, origin, 0.0, 10.0, -5.0, 0.0, PointerPhase::Hover,
               PointerKind::Pen);
    sendTablet(m_pen.get(), Qt::LeftButton, origin, 0.2, 20.0, 15.0, 30.0, PointerPhase::Press,
               PointerKind::Pen);
    constexpr int kMoves = 60;
    for (int i = 1; i <= kMoves; ++i) {
        const double t = static_cast<double>(i) / kMoves;
        double pressure = 0.5 + 0.45 * std::sin(t * 6.283185307179586 * 1.5);
        if (i == 20) {
            pressure = 1.7; // a driver's out-of-range reading: recorded as 1.0
        } else if (i == 40) {
            pressure = -0.2; // recorded as 0.0
        }
        sendTablet(m_pen.get(), Qt::LeftButton, origin + QPointF(4.0 * i, 1.5 * i), pressure, 20.0 + 0.5 * i,
                   15.0 - 0.25 * i, 30.0 + i, PointerPhase::Move, PointerKind::Pen);
    }
    const QPointF lift = origin + QPointF(4.0 * kMoves, 1.5 * kMoves);
    sendTablet(m_pen.get(), Qt::NoButton, lift, 0.0, 50.0, 0.0, 90.0, PointerPhase::Release,
               PointerKind::Pen);
    if (const QString failure = checkPanel(m_expected.back(), QStringLiteral("the pen stroke"));
        !failure.isEmpty()) {
        finish(SmokeResult::WrongInput, QStringLiteral("FAIL, ") + failure);
        return;
    }
    savePanel(QStringLiteral("tablet_dock.png"));

    // The eraser end: a short stroke tilted the other way.
    sendTablet(m_eraser.get(), Qt::LeftButton, origin, 0.5, -30.0, 40.0, -45.0, PointerPhase::Press,
               PointerKind::Eraser);
    sendTablet(m_eraser.get(), Qt::LeftButton, origin + QPointF(10, 0), 0.5, -30.0, 40.0, -45.0,
               PointerPhase::Move, PointerKind::Eraser);
    if (const QString failure = checkPanel(m_expected.back(), QStringLiteral("the eraser"));
        !failure.isEmpty() || !m_window->tabletDock()->pointerText().contains(TabletDock::tr("Eraser"))) {
        finish(SmokeResult::WrongInput,
               QStringLiteral("FAIL, ") +
                   (failure.isEmpty() ? QStringLiteral("the panel does not name the eraser") : failure));
        return;
    }
    sendTablet(m_eraser.get(), Qt::NoButton, origin + QPointF(10, 0), 0.0, -30.0, 40.0, -45.0,
               PointerPhase::Release, PointerKind::Eraser);

    // A mouse without a pen: pressure 1.0 while the button is down.
    const QPointF mouse(300.0, 200.0);
    sendMouse(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton, mouse, PointerPhase::Press);
    sendMouse(QEvent::MouseMove, Qt::LeftButton, Qt::NoButton, mouse + QPointF(15, 5), PointerPhase::Move);
    sendMouse(QEvent::MouseButtonRelease, Qt::NoButton, Qt::LeftButton, mouse + QPointF(15, 5),
              PointerPhase::Release);
    if (const QString failure = checkPanel(m_expected.back(), QStringLiteral("the mouse"));
        !failure.isEmpty()) {
        finish(SmokeResult::WrongInput, QStringLiteral("FAIL, ") + failure);
        return;
    }

    if (const QString failure = checkRecorded(); !failure.isEmpty()) {
        finish(SmokeResult::WrongInput, QStringLiteral("FAIL, ") + failure);
        return;
    }
    const double rate = m_window->pointerInput()->recorder().eventRate(1.0);
    if (std::fabs(rate - 1000.0 / kStepMs) > 0.5) {
        finish(SmokeResult::WrongInput,
               QStringLiteral("FAIL, event rate %1 per second, expected %2").arg(rate).arg(1000.0 / kStepMs));
        return;
    }
    // The pressure graph is a custom widget: it must expose its own accessible
    // interface (a Chart with a summary), not a nameless generic one.
    QAccessibleInterface* graph = QAccessible::queryAccessibleInterface(m_window->tabletDock()->graph());
    const QString highest = QLocale().toString(1.0, 'f', 2); // the mouse samples
    if (graph == nullptr || graph->role() != QAccessible::Chart ||
        !graph->text(QAccessible::Description).contains(highest)) {
        finish(SmokeResult::WrongInput, QStringLiteral("FAIL, the pressure graph's accessible interface is "
                                                       "missing or does not describe the pressure"));
        return;
    }
    const QString api = checkTabletApiSwitch();
    if (api.startsWith(QStringLiteral("FAIL"))) {
        finish(SmokeResult::WrongInput, api);
        return;
    }
    if (validationErrorCount() > 0) {
        finish(SmokeResult::ValidationErrors,
               QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                   .arg(validationErrorCount()));
        return;
    }
    finish(SmokeResult::Pass,
           QStringLiteral("PASS, %1 samples recorded as sent (pen, eraser, mouse; pressure "
                          "clamped to 0..1; no duplicate synthesized mouse samples), %2 "
                          "events/s, panel %3; %4")
               .arg(m_expected.size())
               .arg(rate, 0, 'f', 0)
               .arg(m_directTrigger ? QStringLiteral("opened by its action (window not active)")
                                    : QStringLiteral("opened by its hotkey"))
               .arg(api));
}

QString TabletSmokeTest::checkTabletApiSwitch() {
    if (!platform::tabletApiSelectable()) {
        return platform::activeTabletApi() == platform::TabletApi::SystemDefault
                   ? QStringLiteral("tablet API: the system's (no choice on this OS)")
                   : QStringLiteral("FAIL, a tablet API is reported where there is no choice");
    }
    // Windows: switch to Wintab (it stays on Windows Ink without wintab32.dll) and back.
    const platform::TabletApi wintab = platform::setTabletApi(platform::TabletApi::Wintab);
    const platform::TabletApi ink = platform::setTabletApi(platform::TabletApi::WindowsInk);
    if (ink != platform::TabletApi::WindowsInk) {
        return QStringLiteral("FAIL, could not switch the tablet API back to Windows Ink");
    }
    return wintab == platform::TabletApi::Wintab
               ? QStringLiteral("tablet API switched to Wintab and back to Windows Ink")
               : QStringLiteral("tablet API: Wintab unavailable (no wintab32.dll), Windows Ink kept");
}

void TabletSmokeTest::savePanel(const QString& name) {
    if (m_outputDirectory.isEmpty()) {
        return;
    }
    const QString path = QDir(m_outputDirectory).filePath(name);
    if (!m_window->tabletDock()->grab().save(path)) {
        spdlog::warn("Could not save {}", path.toStdString());
    }
}

void TabletSmokeTest::finish(SmokeResult result, const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
