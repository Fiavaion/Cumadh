#pragma once

// `cumadh --smoke-tablet [--smoke-output <dir>]`: checks pen input recording (PRD M1
// "QTabletEvent pressure/tilt logged and visualised") without tablet hardware.
//
// Synthetic pen, eraser and mouse input enters through QWindowSystemInterface, the
// entry point Qt's platform plugins use for hardware events, so it passes through
// QGuiApplication's tablet processing (and its mouse synthesis) exactly as a real pen's
// does. The test then checks, sample by sample, that the recorder holds what was sent:
// position, pressure clamped to 0..1, tilt, rotation, tool, device and phase; that the
// mouse events Qt synthesizes from the pen are not recorded twice; that plain mouse
// input records pressure 1.0; the event rate; and that the Tablet Diagnostics panel,
// opened with its hotkey, shows the latest values; and, on Windows, that the tablet API
// can be switched to Wintab (where wintab32.dll exists) and back to Windows Ink. With
// --smoke-output the panel is saved as tablet_dock.png.

#include "app/smoke_test.h"
#include "core/input/pointer_sample.h"

#include <QEvent>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <memory>
#include <vector>

class QPointingDevice;

namespace cumadh::app {

class MainWindow;

class TabletSmokeTest final : public QObject {
    Q_OBJECT

  public:
    TabletSmokeTest(MainWindow* window, const QString& outputDirectory);
    ~TabletSmokeTest() override;

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    void run();
    QString openPanelWithHotkey();
    QString checkRecorded() const;
    QString checkPanel(const input::PointerSample& expected, const QString& step);
    // Switches the tablet API to Wintab and back (Windows); a result starting "FAIL"
    // is a failure, anything else describes what happened.
    QString checkTabletApiSwitch();
    void sendTablet(const QPointingDevice* device, Qt::MouseButtons buttons, QPointF at, double pressure,
                    double tiltX, double tiltY, double rotation, input::PointerPhase phase,
                    input::PointerKind kind);
    void sendMouse(QEvent::Type type, Qt::MouseButtons buttons, Qt::MouseButton button, QPointF at,
                   input::PointerPhase phase);
    void savePanel(const QString& name);
    void finish(SmokeResult result, const QString& message);

    MainWindow* m_window;
    QString m_outputDirectory;
    std::unique_ptr<QPointingDevice> m_pen;
    std::unique_ptr<QPointingDevice> m_eraser;
    std::vector<input::PointerSample> m_expected; // what the recorder must hold, in order
    quint64 m_timestamp = 100'000;                // ms; 5 ms per event = 200 events/s
    bool m_directTrigger = false;
    bool m_finished = false;
    QTimer m_watchdog;
};

} // namespace cumadh::app
