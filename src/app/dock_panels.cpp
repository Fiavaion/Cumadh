#include "app/dock_panels.h"

#include <QApplication>
#include <QDockWidget>
#include <QEvent>
#include <QLayout>
#include <QMainWindow>
#include <QTimer>

namespace cumadh::app {
namespace {

// Enables a panel's content exactly while the panel is on screen.
void syncPanel(QDockWidget* dock) {
    if (QWidget* content = dock->widget()) {
        content->setEnabled(panelOnScreen(dock));
    }
}

// Watches a window's docks: Qt moves a dock off screen and back (a geometry change) when
// its tab leaves or reaches the front, and says so with visibilityChanged.
class PanelFocusTracker final : public QObject {
  public:
    explicit PanelFocusTracker(QMainWindow* window) : QObject(window) {}

    void track(QDockWidget* dock) {
        dock->installEventFilter(this);
        connect(dock, &QDockWidget::visibilityChanged, this, [dock] { syncPanel(dock); });
        connect(dock, &QDockWidget::topLevelChanged, this, [dock] { syncPanel(dock); });
        syncPanel(dock);
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::Show:
        case QEvent::Hide: syncPanel(static_cast<QDockWidget*>(watched)); break;
        default: break;
        }
        return false;
    }
};

// The first control of `dock` that Tab can reach, in the window's focus order.
QWidget* firstControl(QDockWidget* dock) {
    QWidget* content = dock->widget();
    if (content == nullptr) {
        return nullptr;
    }
    for (QWidget* w = content->nextInFocusChain(); w != content; w = w->nextInFocusChain()) {
        if (content->isAncestorOf(w) && (w->focusPolicy() & Qt::TabFocus) && w->isVisible() &&
            w->isEnabled()) {
            return w;
        }
    }
    return nullptr;
}

bool focusPanel(QDockWidget* dock) {
    syncPanel(dock);
    QWidget* first = firstControl(dock);
    if (first == nullptr || !panelOnScreen(dock)) {
        return false;
    }
    first->activateWindow(); // a floating panel is a window of its own
    first->setFocus(Qt::ShortcutFocusReason);
    return true;
}

} // namespace

bool panelOnScreen(const QDockWidget* dock) { return dock->isVisible() && !dock->visibleRegion().isEmpty(); }

QDockWidget* panelOf(const QWidget* widget) {
    for (const QWidget* w = widget; w != nullptr; w = w->parentWidget()) {
        if (auto* dock = qobject_cast<QDockWidget*>(const_cast<QWidget*>(w))) {
            return dock;
        }
    }
    return nullptr;
}

void trackPanelFocus(QMainWindow* window) {
    auto* tracker = new PanelFocusTracker(window);
    for (QDockWidget* dock : window->findChildren<QDockWidget*>()) {
        tracker->track(dock);
    }
}

void showPanel(QDockWidget* dock) {
    dock->show();
    dock->raise(); // a tabbed panel's tab to the front
    if (QWidget* parent = dock->parentWidget(); parent != nullptr && parent->layout() != nullptr) {
        parent->layout()->activate(); // place a panel just shown now, not at the next event
    }
    if (!focusPanel(dock)) {
        // Not placed yet (the window is being shown): once the layout has run.
        QTimer::singleShot(0, dock, [dock] { focusPanel(dock); });
    }
}

void closeFocusedPanel(QMainWindow* window) {
    QDockWidget* dock = panelOf(QApplication::focusWidget());
    if (dock == nullptr) {
        return;
    }
    dock->close();
    if (QWidget* central = window->centralWidget()) {
        window->activateWindow();
        central->setFocus(Qt::OtherFocusReason);
    }
}

} // namespace cumadh::app
