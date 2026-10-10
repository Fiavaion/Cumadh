#include "app/window_placement.h"

#include <QEvent>
#include <QGuiApplication>
#include <QPointer>
#include <QScreen>
#include <QTimer>
#include <QWidget>

#include <algorithm>

namespace cre::app {

QRect placeOnScreens(const QRect& frame, const QList<QRect>& available, const QRect& primary,
                     const QSize& minimum) {
    if (available.isEmpty() || primary.isEmpty()) {
        return frame;
    }
    // The screen showing most of the window decides whether it is on a screen at all.
    QRect best;
    qint64 bestArea = 0;
    for (const QRect& screen : available) {
        const QRect shown = frame.intersected(screen);
        const qint64 area = static_cast<qint64>(shown.width()) * shown.height();
        if (!shown.isEmpty() && area > bestArea) {
            best = screen;
            bestArea = area;
        }
    }
    if (bestArea > 0) {
        const QRect shown = frame.intersected(best);
        const bool visible = shown.width() >= std::min(frame.width(), kMinimumVisibleExtent) &&
                             shown.height() >= std::min(frame.height(), kMinimumVisibleExtent);
        const bool fits = frame.width() <= best.width() && frame.height() <= best.height();
        if (visible && fits) {
            return frame;
        }
    }
    // Onto the primary screen: as large as it was, up to the screen, but never below the
    // least size the window takes; centred, the top-left kept on the screen.
    const QSize size = frame.size().boundedTo(primary.size()).expandedTo(minimum);
    const int x = primary.x() + std::max(0, (primary.width() - size.width()) / 2);
    const int y = primary.y() + std::max(0, (primary.height() - size.height()) / 2);
    return {QPoint(x, y), size};
}

namespace {

// Watches one window and the screens; applies the rule when the window is shown or a
// screen changes (a frame later, once the system has placed the window or moved it).
class ScreenKeeper final : public QObject {
  public:
    ScreenKeeper(QWidget* window, WindowPlacement placement)
        : QObject(window), m_window(window), m_placement(placement) {
        window->installEventFilter(this);
        auto* app = qobject_cast<QGuiApplication*>(QGuiApplication::instance());
        connect(app, &QGuiApplication::screenAdded, this, [this](QScreen* screen) {
            watch(screen);
            later();
        });
        connect(app, &QGuiApplication::screenRemoved, this, [this] { later(); });
        connect(app, &QGuiApplication::primaryScreenChanged, this, [this] { later(); });
        for (QScreen* screen : QGuiApplication::screens()) {
            watch(screen);
        }
    }

    void apply() {
        if (m_window == nullptr || m_window->isMaximized() || m_window->isFullScreen() ||
            m_window->isMinimized()) {
            return;
        }
        const QScreen* primaryScreen = QGuiApplication::primaryScreen();
        if (primaryScreen == nullptr) {
            return;
        }
        const QRect primary = primaryScreen->availableGeometry();
        QList<QRect> available;
        if (m_placement == WindowPlacement::PrimaryScreen) {
            available.append(primary);
        } else {
            for (const QScreen* screen : QGuiApplication::screens()) {
                available.append(screen->availableGeometry());
            }
        }
        // Before the window is first shown its frame is not known: its geometry stands in.
        const QRect frame = m_window->frameGeometry();
        const QSize margins = frame.size() - m_window->size();
        const QSize minimum = m_window->minimumSizeHint().expandedTo(m_window->minimumSize()) + margins;
        const QRect target = placeOnScreens(frame, available, primary, minimum);
        if (target == frame) {
            return;
        }
        m_window->resize(target.size() - margins);
        m_window->move(target.topLeft()); // a top-level's position is its frame's
    }

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == m_window && event->type() == QEvent::Show) {
            later();
        }
        return QObject::eventFilter(watched, event);
    }

  private:
    void watch(QScreen* screen) {
        connect(screen, &QScreen::availableGeometryChanged, this, [this] { later(); });
    }
    void later() {
        QTimer::singleShot(0, this, [this] { apply(); });
    }

    QPointer<QWidget> m_window;
    WindowPlacement m_placement;
};

} // namespace

void keepOnScreen(QWidget* window, WindowPlacement placement) {
    auto* keeper = new ScreenKeeper(window, placement); // owned by the window
    if (window->isVisible()) {
        keeper->apply();
    } else if (placement == WindowPlacement::PrimaryScreen) {
        // Placed by Cré, not the system: an unshown window has no frame yet, so this puts
        // its client area on the primary screen (and in it); the check after show() adds
        // the frame. AsPlaced leaves the first placement to the system.
        if (const QScreen* primary = QGuiApplication::primaryScreen(); primary != nullptr) {
            window->move(primary->availableGeometry().topLeft());
            keeper->apply();
        }
    }
}

} // namespace cre::app
