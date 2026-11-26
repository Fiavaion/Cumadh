// Keeps a top-level window on a screen.
//
// Windows may place a new window off every screen: with a portrait display to the left of
// the primary, the main window at QT_SCALE_FACTOR=2 opened at x = -7691, where no frame was
// ever presented (TECHNICAL_DEBT.md TD-072). A monitor unplugged while the app runs can strand
// it the same way. The rule (placeOnScreens) is pure, so it is unit tested without screens;
// keepOnScreen applies it to a window when it is shown and whenever the screens change.

#pragma once

#include <QList>
#include <QRect>

class QWidget;

namespace cumadh::app {

// How much of a window must lie on a screen's available geometry for it to count as on that
// screen: a corner this big (or the whole window, if smaller), enough to grab and move it.
inline constexpr int kMinimumVisibleExtent = 64;

// The frame geometry `frame` should have, given the screens' available geometries
// (`available`) and the primary screen's (`primary`). `frame` is returned unchanged while it
// shows at least kMinimumVisibleExtent of itself on one screen and is no larger than that
// screen. Otherwise it is moved onto `primary`, centred, and shrunk to fit it, but not below
// `minimum` (the least frame size the window takes; its top-left is then kept on `primary`).
// With no screens, `frame`.
QRect placeOnScreens(const QRect& frame, const QList<QRect>& available, const QRect& primary,
                     const QSize& minimum = {});

enum class WindowPlacement {
    AsPlaced,      // first placed by the system
    PrimaryScreen, // first placed on the primary screen by Cumadh: scripted runs (smokes, benches)
};

// Applies placeOnScreens to top-level `window` each time it is shown and when a screen is
// added, removed or changes its available geometry (and now, if it is already shown).
// PrimaryScreen also puts it on the primary screen before it is first shown, so the system
// does not choose; afterwards every screen counts, so a run may move it to another one
// (--bench-screen). A maximised, minimised or full-screen window is left alone. Call before
// show().
void keepOnScreen(QWidget* window, WindowPlacement placement);

} // namespace cumadh::app
