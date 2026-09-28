#include "app/tablet_dock.h"

#include "app/pressure_graph.h"
#include "app/viewport/pointer_input.h"
#include "app/widget_keys.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

namespace cre::app {
namespace {

constexpr int kRefreshMs = 50;
constexpr double kRateWindowSeconds = 1.0;

QString deviceName(input::PointerDevice device) {
    switch (device) {
    case input::PointerDevice::Mouse: return TabletDock::tr("Mouse");
    case input::PointerDevice::Stylus: return TabletDock::tr("Stylus");
    case input::PointerDevice::Airbrush: return TabletDock::tr("Airbrush");
    case input::PointerDevice::Puck: return TabletDock::tr("Puck");
    case input::PointerDevice::TouchScreen: return TabletDock::tr("Touch screen");
    case input::PointerDevice::TouchPad: return TabletDock::tr("Touch pad");
    case input::PointerDevice::Unknown: break;
    }
    return TabletDock::tr("Unknown");
}

QString kindName(input::PointerKind kind) {
    switch (kind) {
    case input::PointerKind::Pen: return TabletDock::tr("Pen tip");
    case input::PointerKind::Eraser: return TabletDock::tr("Eraser");
    case input::PointerKind::Cursor: return TabletDock::tr("Puck cursor");
    case input::PointerKind::Finger: return TabletDock::tr("Finger");
    case input::PointerKind::Mouse: return TabletDock::tr("Mouse");
    case input::PointerKind::Unknown: break;
    }
    return TabletDock::tr("Unknown");
}

QString phaseName(input::PointerPhase phase) {
    switch (phase) {
    case input::PointerPhase::Hover: return TabletDock::tr("hovering");
    case input::PointerPhase::Press: return TabletDock::tr("pressed");
    case input::PointerPhase::Move: return TabletDock::tr("in contact");
    case input::PointerPhase::Release: return TabletDock::tr("released");
    }
    return QString();
}

// A read-only value that Tab can reach, so screen-reader users can read it.
QLabel* makeValue(QWidget* parent, const QString& accessibleName) {
    auto* label = new QLabel(TabletDock::tr("–"), parent);
    label->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
    label->setFocusPolicy(Qt::StrongFocus);
    label->setAccessibleName(accessibleName);
    // A focused label shows only a text caret; frame it in the highlight colour so
    // keyboard focus is plainly visible (.claude/rules/accessibility.md).
    label->setStyleSheet(QStringLiteral("QLabel { border: 2px solid transparent; padding: 1px; }"
                                        "QLabel:focus { border-color: palette(highlight); }"));
    return label;
}

} // namespace

TabletDock::TabletDock(PointerInputRecorder* input, QWidget* parent)
    : QDockWidget(tr("Tablet Diagnostics"), parent), m_input(input) {
    setObjectName(QStringLiteral("dock.tabletDiagnostics"));
    auto* contents = new QWidget(this);

    m_device = makeValue(contents, tr("Input device"));
    m_pointer = makeValue(contents, tr("Pointer"));
    m_pressure = makeValue(contents, tr("Pressure, 0 to 1"));
    m_tilt = makeValue(contents, tr("Tilt"));
    m_rotation = makeValue(contents, tr("Rotation"));
    m_position = makeValue(contents, tr("Position in the viewport"));
    m_rate = makeValue(contents, tr("Events per second"));
    m_count = makeValue(contents, tr("Samples recorded"));
    m_api = makeValue(contents, tr("Tablet API"));
    m_graph = new PressureGraph(contents);
    m_clear = new QPushButton(tr("C&lear"), contents);
    m_clear->setToolTip(tr("Forget the recorded samples"));

    auto* form = new QFormLayout;
    form->addRow(tr("Device:"), m_device);
    form->addRow(tr("Pointer:"), m_pointer);
    form->addRow(tr("Pressure:"), m_pressure);
    form->addRow(tr("Tilt:"), m_tilt);
    form->addRow(tr("Rotation:"), m_rotation);
    form->addRow(tr("Position:"), m_position);
    form->addRow(tr("Event rate:"), m_rate);
    form->addRow(tr("Samples:"), m_count);
    form->addRow(tr("Tablet API:"), m_api);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(m_clear);

    auto* layout = new QVBoxLayout(contents);
    layout->addLayout(form);
    layout->addWidget(m_graph);
    layout->addLayout(buttons);
    layout->addStretch();
    setWidget(contents);
    keepKeysForWidgets(contents);

    connect(m_clear, &QPushButton::clicked, m_input, &PointerInputRecorder::clear);
    connect(m_input, &PointerInputRecorder::recorded, this, [this] {
        m_dirty = true;
        m_sinceLastSample.start();
    });
    // Refresh at a steady rate while visible, not per event: a pen sends up to 1000
    // events a second, far more than anyone can read.
    connect(&m_refreshTimer, &QTimer::timeout, this, [this] {
        // Once input stops, the rate falls to 0 after a window without samples.
        if (m_dirty || (idle() && !m_idleShown)) {
            refresh();
        }
    });
    connect(this, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible) {
            refresh();
            m_refreshTimer.start(kRefreshMs);
        } else {
            m_refreshTimer.stop();
        }
    });
    refresh();
}

bool TabletDock::idle() const {
    return m_sinceLastSample.isValid() &&
           m_sinceLastSample.elapsed() > static_cast<qint64>(kRateWindowSeconds * 1000);
}

void TabletDock::setTabletApi(const QString& description) { m_api->setText(description); }

void TabletDock::refresh() {
    m_dirty = false;
    const input::InputRecorder& recorder = m_input->recorder();
    const QLocale locale;
    m_count->setText(locale.toString(static_cast<qulonglong>(recorder.totalRecorded())));
    m_graph->setSamples(recorder);
    if (recorder.empty()) {
        const QString none = tr("–");
        for (QLabel* label : {m_device, m_pointer, m_pressure, m_tilt, m_rotation, m_position}) {
            label->setText(none);
        }
        m_rate->setText(locale.toString(0));
        return;
    }
    const input::PointerSample& sample = recorder.latest();
    m_device->setText(deviceName(sample.device));
    m_pointer->setText(tr("%1, %2").arg(kindName(sample.kind), phaseName(sample.phase)));
    m_pressure->setText(locale.toString(sample.pressure, 'f', 3));
    m_tilt->setText(
        tr("X %1°, Y %2°").arg(locale.toString(sample.tiltX, 'f', 1), locale.toString(sample.tiltY, 'f', 1)));
    m_rotation->setText(tr("%1°").arg(locale.toString(sample.rotation, 'f', 1)));
    m_position->setText(tr("%1, %2").arg(locale.toString(sample.position.x, 'f', 1),
                                         locale.toString(sample.position.y, 'f', 1)));
    m_idleShown = idle();
    const double rate = m_idleShown ? 0.0 : recorder.eventRate(kRateWindowSeconds);
    m_rate->setText(tr("%1 per second").arg(locale.toString(rate, 'f', 0)));
}

QString TabletDock::pressureText() const { return m_pressure->text(); }
QString TabletDock::pointerText() const { return m_pointer->text(); }
QString TabletDock::tiltText() const { return m_tilt->text(); }

} // namespace cre::app
