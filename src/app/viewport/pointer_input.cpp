#include "app/viewport/pointer_input.h"

#include <QMouseEvent>
#include <QPointingDevice>
#include <QTabletEvent>
#include <QWindow>

namespace cumadh::app {
namespace {

input::PointerKind toKind(QPointingDevice::PointerType type) {
    switch (type) {
    case QPointingDevice::PointerType::Pen: return input::PointerKind::Pen;
    case QPointingDevice::PointerType::Eraser: return input::PointerKind::Eraser;
    case QPointingDevice::PointerType::Cursor: return input::PointerKind::Cursor;
    case QPointingDevice::PointerType::Finger: return input::PointerKind::Finger;
    case QPointingDevice::PointerType::Generic: return input::PointerKind::Mouse;
    default: return input::PointerKind::Unknown;
    }
}

input::PointerDevice toDevice(QInputDevice::DeviceType type) {
    switch (type) {
    case QInputDevice::DeviceType::Mouse: return input::PointerDevice::Mouse;
    case QInputDevice::DeviceType::Stylus: return input::PointerDevice::Stylus;
    case QInputDevice::DeviceType::Airbrush: return input::PointerDevice::Airbrush;
    case QInputDevice::DeviceType::Puck: return input::PointerDevice::Puck;
    case QInputDevice::DeviceType::TouchScreen: return input::PointerDevice::TouchScreen;
    case QInputDevice::DeviceType::TouchPad: return input::PointerDevice::TouchPad;
    default: return input::PointerDevice::Unknown;
    }
}

// Qt's button bits for left, right and middle are 1, 2 and 4, as PointerSample's are;
// the barrel and extra buttons follow.
uint8_t toButtons(Qt::MouseButtons buttons) { return static_cast<uint8_t>(buttons.toInt() & 0xFF); }

double seconds(quint64 timestampMs) { return static_cast<double>(timestampMs) / 1000.0; }

Vec2 toVec2(QPointF p) { return {static_cast<float>(p.x()), static_cast<float>(p.y())}; }

} // namespace

input::PointerSample toPointerSample(const QTabletEvent& event) {
    input::PointerSample sample;
    sample.timeSeconds = seconds(event.timestamp());
    sample.position = toVec2(event.position());
    sample.pressure = static_cast<float>(event.pressure());
    sample.tiltX = static_cast<float>(event.xTilt());
    sample.tiltY = static_cast<float>(event.yTilt());
    sample.rotation = static_cast<float>(event.rotation());
    sample.kind = toKind(event.pointerType());
    sample.device = toDevice(event.deviceType());
    sample.buttons = toButtons(event.buttons());
    switch (event.type()) {
    case QEvent::TabletPress: sample.phase = input::PointerPhase::Press; break;
    case QEvent::TabletRelease: sample.phase = input::PointerPhase::Release; break;
    default:
        sample.phase =
            event.buttons() != Qt::NoButton ? input::PointerPhase::Move : input::PointerPhase::Hover;
        break;
    }
    return sample;
}

PointerInputRecorder::PointerInputRecorder(QWindow* window) : QObject(window), m_window(window) {
    m_window->installEventFilter(this);
}

void PointerInputRecorder::clear() {
    m_recorder.clear();
    emit recorded();
}

bool PointerInputRecorder::eventFilter(QObject* watched, QEvent* event) {
    if (watched != m_window) {
        return false;
    }
    switch (event->type()) {
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TabletRelease: recordTablet(*static_cast<QTabletEvent*>(event)); break;
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseMove: recordMouse(*static_cast<QMouseEvent*>(event)); break;
    default: break;
    }
    return false; // observe only: navigation and Qt's mouse synthesis still see the event
}

void PointerInputRecorder::recordTablet(const QTabletEvent& event) {
    m_recorder.record(toPointerSample(event));
    emit recorded();
}

void PointerInputRecorder::recordMouse(const QMouseEvent& event) {
    // A mouse event that Qt or the OS made from pen or touch input repeats a sample
    // that was already recorded from the tablet event.
    const QPointingDevice* device = event.pointingDevice();
    if (event.source() != Qt::MouseEventNotSynthesized ||
        (device != nullptr && device->type() != QInputDevice::DeviceType::Mouse)) {
        return;
    }
    input::PointerPhase phase = input::PointerPhase::Move;
    if (event.type() == QEvent::MouseButtonPress) {
        phase = input::PointerPhase::Press;
    } else if (event.type() == QEvent::MouseButtonRelease) {
        phase = input::PointerPhase::Release;
    } else if (event.buttons() == Qt::NoButton) {
        return; // hovering: not part of any stroke
    }
    m_recorder.record(input::mouseSample(seconds(event.timestamp()), toVec2(event.position()), phase,
                                         toButtons(event.buttons())));
    emit recorded();
}

} // namespace cumadh::app
