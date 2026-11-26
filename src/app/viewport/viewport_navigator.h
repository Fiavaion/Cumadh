#pragma once

// Qt side of viewport navigation (MUDBOX_PARITY §2): translates the viewport window's
// mouse and wheel events into calls on the Qt-free input::NavigationController, which
// owns the gesture logic and the camera maths. Nothing here computes camera motion.

#include "core/input/navigation_controller.h"

#include <QEvent>
#include <QObject>
#include <QPointF>

class QMouseEvent;

namespace cumadh::app {

class VulkanViewport;

class ViewportNavigator final : public QObject {
    Q_OBJECT

  public:
    // Starts filtering `viewport`'s input events. The viewport must outlive this.
    explicit ViewportNavigator(VulkanViewport* viewport);

    input::NavigationController& controller() { return m_controller; }

    // §2 "Tumble on object": a bound click (Maya: Alt+MMB) puts the tumble pivot on
    // the surface under the cursor, without moving the view.
    void setTumbleOnObject(bool on) { m_tumbleOnObject = on; }
    bool tumbleOnObject() const { return m_tumbleOnObject; }

    // Sets the tumble pivot to the surface under `pixel` (viewport coordinates); the
    // view does not move. Returns false, leaving the camera alone, when nothing is
    // under it.
    bool pivotAt(QPointF pixel);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    bool handleMouse(QEvent::Type type, const QMouseEvent& event);

    VulkanViewport* m_viewport;
    input::NavigationController m_controller;
    bool m_tumbleOnObject = false;
};

} // namespace cumadh::app
