// Keeping windows on a screen (app/window_placement.h, TECHNICAL_DEBT.md TD-072).

#include "app/window_placement.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QScreen>
#include <QWidget>

#include <catch2/catch_test_macros.hpp>

using cumadh::app::placeOnScreens;

namespace {

// The dev machine's layout when TD-072 was found: a portrait display left of the primary,
// and a third to its right (available geometries, taskbar on the primary).
const QRect kPrimary(0, 0, 2560, 1400);
const QRect kPortrait(-1440, -600, 1440, 2560);
const QRect kRight(2560, 0, 1920, 1080);
const QList<QRect> kScreens{kPortrait, kPrimary, kRight};

} // namespace

TEST_CASE("Window placement: a window on a screen stays where it is", "[window-placement]") {
    const QRect onPrimary(100, 80, 1280, 800);
    CHECK(placeOnScreens(onPrimary, kScreens, kPrimary) == onPrimary);
    const QRect onPortrait(-1400, 0, 1200, 1600);
    CHECK(placeOnScreens(onPortrait, kScreens, kPrimary) == onPortrait);
    // Across two screens, most of it on one it fits: still where the user put it.
    const QRect straddling(2000, 100, 1280, 800);
    CHECK(placeOnScreens(straddling, kScreens, kPrimary) == straddling);
    // Partly off the screens but with a corner to grab.
    const QRect hanging(-1440 - 600, 0, 1280, 800);
    CHECK(placeOnScreens(hanging, kScreens, kPrimary) == hanging);
}

TEST_CASE("Window placement: a window off every screen moves onto the primary", "[window-placement]") {
    // TD-072: the scale-2 smoke window at x = -7691.
    const QRect lost(-7691, 40, 1287, 1047);
    const QRect placed = placeOnScreens(lost, kScreens, kPrimary);
    CHECK(placed.size() == lost.size());
    CHECK(kPrimary.contains(placed));
    CHECK(placed.center().x() == kPrimary.center().x());
    // Only a sliver on a screen counts as off it.
    const QRect sliver(2560 + 1920 - 10, 100, 1280, 800);
    CHECK(kPrimary.contains(placeOnScreens(sliver, kScreens, kPrimary)));
}

TEST_CASE("Window placement: a window on an unplugged monitor moves onto the primary", "[window-placement]") {
    const QRect onRight(2700, 100, 1280, 800);
    REQUIRE(placeOnScreens(onRight, kScreens, kPrimary) == onRight);
    const QList<QRect> unplugged{kPortrait, kPrimary};
    const QRect placed = placeOnScreens(onRight, unplugged, kPrimary);
    CHECK(kPrimary.contains(placed));
    CHECK(placed.size() == onRight.size());
}

TEST_CASE("Window placement: a window larger than its screen is fitted to the primary",
          "[window-placement]") {
    const QRect huge(0, 0, 3862, 3140);
    const QRect placed = placeOnScreens(huge, kScreens, kPrimary);
    CHECK(placed == kPrimary);
    // A small primary: shrunk to it, but not below the window's least size, and then its
    // top-left (title bar) stays on the primary.
    const QRect small(0, 0, 853, 440);
    const QRect atLeast = placeOnScreens(huge, {small}, small, QSize(1000, 600));
    CHECK(atLeast.size() == QSize(1000, 600));
    CHECK(atLeast.topLeft() == small.topLeft());
}

TEST_CASE("Window placement: no screens leave the window alone", "[window-placement]") {
    const QRect any(-5000, -5000, 100, 100);
    CHECK(placeOnScreens(any, {}, QRect()) == any);
}

TEST_CASE("Window placement: keepOnScreen brings a lost window back when shown", "[window-placement]") {
    const QScreen* primary = QGuiApplication::primaryScreen();
    REQUIRE(primary != nullptr);
    QRect everything;
    for (const QScreen* screen : QGuiApplication::screens()) {
        everything = everything.united(screen->geometry());
    }
    QWidget window;
    window.resize(320, 240);
    window.move(everything.left() - 5000, everything.top() - 5000); // off every screen
    cumadh::app::keepOnScreen(&window, cumadh::app::WindowPlacement::AsPlaced);
    window.show();
    QElapsedTimer waited;
    waited.start();
    bool onScreen = false;
    while (!onScreen && waited.elapsed() < 5000) {
        QApplication::processEvents(QEventLoop::AllEvents, 50);
        for (const QScreen* screen : QGuiApplication::screens()) {
            onScreen = onScreen || screen->availableGeometry().intersects(window.frameGeometry());
        }
    }
    INFO("frame " << window.frameGeometry().x() << "," << window.frameGeometry().y());
    CHECK(onScreen);
}
