#pragma once

// Records the viewport's pen and mouse input (PRD M1 tablet input; ARCHITECTURE §3:
// the UI thread only records input). QTabletEvent and QMouseEvent become Qt-free
// input::PointerSample values in an input::InputRecorder, which M2's stroke pipeline
// will read. Nothing here acts on the input.
//
// Tablet events are observed, not accepted, so Qt still turns them into mouse events
// (Qt::AA_SynthesizeMouseForUnhandledTabletEvents): navigating with a pen keeps
// working. Those synthesized mouse events are not recorded a second time. Mouse input
// is recorded only while a button is held (press, drag, release), with pressure 1.0.

#include "core/input/input_recorder.h"

#include <QObject>

class QMouseEvent;
class QTabletEvent;
class QWindow;

namespace cumadh::app {

class PointerInputRecorder final : public QObject {
    Q_OBJECT

  public:
    // Starts filtering `window`'s pointer events. The window must outlive this.
    explicit PointerInputRecorder(QWindow* window);

    const input::InputRecorder& recorder() const { return m_recorder; }
    void clear();

  signals:
    // After each recorded sample (and after clear()).
    void recorded();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void recordTablet(const QTabletEvent& event);
    void recordMouse(const QMouseEvent& event);

    QWindow* m_window;
    input::InputRecorder m_recorder;
};

// The Qt -> Qt-free conversion, public for the tablet smoke test.
input::PointerSample toPointerSample(const QTabletEvent& event);

} // namespace cumadh::app
