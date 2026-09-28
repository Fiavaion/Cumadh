#pragma once

// The Tablet diagnostics panel (PRD M1: "QTabletEvent pressure/tilt logged and
// visualised"). Shows the latest recorded pointer sample: device and tool, pressure
// 0..1, tilt, rotation, position, the event rate, the tablet API in use, and a graph
// of pressure over the last seconds. Hidden by default; View > Tablet Diagnostics and
// its remappable hotkey show it.
//
// Every value is a label that keyboard focus can reach (Tab), so screen readers can
// read them; the graph repeats the pressure row visually.

#include <QDockWidget>
#include <QElapsedTimer>
#include <QTimer>

class QLabel;
class QPushButton;

namespace cre::app {

class PointerInputRecorder;
class PressureGraph;

class TabletDock final : public QDockWidget {
    Q_OBJECT

  public:
    TabletDock(PointerInputRecorder* input, QWidget* parent);

    // The tablet API line, e.g. "Windows Ink" (set once at start-up).
    void setTabletApi(const QString& description);

    // Shows the recorder's current state now (the panel otherwise refreshes about
    // 20 times a second while it is visible).
    void refresh();

    // The displayed texts, for the tablet smoke test.
    QString pressureText() const;
    QString pointerText() const;
    QString tiltText() const;
    PressureGraph* graph() const { return m_graph; }

  private:
    bool idle() const; // no sample for longer than the rate window

    PointerInputRecorder* m_input;
    QLabel* m_device = nullptr;
    QLabel* m_pointer = nullptr;
    QLabel* m_pressure = nullptr;
    QLabel* m_tilt = nullptr;
    QLabel* m_rotation = nullptr;
    QLabel* m_position = nullptr;
    QLabel* m_rate = nullptr;
    QLabel* m_count = nullptr;
    QLabel* m_api = nullptr;
    PressureGraph* m_graph = nullptr;
    QPushButton* m_clear = nullptr;
    QTimer m_refreshTimer;
    QElapsedTimer m_sinceLastSample;
    bool m_dirty = true;
    bool m_idleShown = false; // the shown rate already fell to 0
};

} // namespace cre::app
