#include "app/painting_layout_checks.h"

#include "app/help/tutorial_controller.h"
#include "app/help/tutorial_dock.h"
#include "app/hotkeys.h"
#include "app/layout_presets.h"
#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/properties_dock.h"
#include "app/tool_tile.h"
#include "app/viewport/vulkan_viewport.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QPixmap>
#include <QScreen>
#include <QStatusBar>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace cumadh::app {
namespace {

void settle() {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 300) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    // Qt retires the tab bars of dock groups a re-arrangement breaks up with deleteLater, which a
    // nested processEvents never runs (shell_layout_checks.cpp).
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

// The layout as one preset arranges it.
struct Measure {
    int column = 0;    // the right column's width (Properties)
    int tray = 0;      // the tool tray's height: from under the viewport to the status bar
    int trayLeast = 0; // the tray's least height: its tallest panel's least (Qt's floor for a tab
                       // group; Stamps' and Stencils' grids too), with the tab bar
    int tileWidth = 0; // the front tray's tile width (0: its tiles differ in width)
    int tileLeft = 0;  // the first tile's distance from the tray's left edge
    QString frame;     // empty, or what is wrong with the viewport's frame
};

// The front tray's tiles: all of one width, the first at the left.
void measureTiles(QDockWidget* tray, Measure& measure) {
    const QList<ToolTile*> tiles = tray->findChildren<ToolTile*>();
    if (tiles.isEmpty()) {
        return;
    }
    measure.tileWidth = tiles.front()->width();
    measure.tileLeft = tiles.front()->x();
    for (const ToolTile* tile : tiles) {
        measure.tileWidth = tile->width() == measure.tileWidth ? measure.tileWidth : 0;
        measure.tileLeft = std::min(measure.tileLeft, tile->x());
    }
}

// Empty if the viewport's next frame is its size and shows the mesh in the middle (the camera
// frames it): not black, not the background alone, not a frame of a size it had before.
QString checkFrame(MainWindow* window) {
    VulkanViewport* viewport = window->viewport();
    viewport->requestReadback();
    viewport->requestUpdate();
    QElapsedTimer timer;
    timer.start();
    while (!viewport->readbackRecorded() && timer.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    if (!viewport->readbackRecorded()) {
        return QStringLiteral("no frame was presented in 5 s");
    }
    const ReadbackImage image = viewport->takeReadback();
    if (!image.error.isEmpty()) {
        return image.error;
    }
    const double scale = viewport->devicePixelRatio();
    const int width = static_cast<int>(std::lround(viewport->width() * scale));
    const int height = static_cast<int>(std::lround(viewport->height() * scale));
    if (std::abs(image.width - width) > 1 || std::abs(image.height - height) > 1) {
        return QStringLiteral("the frame is %1 x %2, the viewport %3 x %4")
            .arg(image.width)
            .arg(image.height)
            .arg(width)
            .arg(height);
    }
    const auto differs = [](render::Rgb8 a, render::Rgb8 b) {
        return std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)}) > 24;
    };
    const render::Rgb8 corner = image.at(0, 0);
    int brightest = 0;
    for (const render::Rgb8 c : image.pixels) {
        brightest = std::max({brightest, int(c.r), int(c.g), int(c.b)});
    }
    int mesh = 0;
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            mesh += differs(image.at(image.width / 2 + dx, image.height / 2 + dy), corner) ? 1 : 0;
        }
    }
    if (brightest < 8) {
        return QStringLiteral("the frame is black");
    }
    if (mesh < 25) {
        return QStringLiteral("the middle of the frame is the background (%1 of 25 pixels differ)").arg(mesh);
    }
    return {};
}

Measure measure(MainWindow* window, QDockWidget* frontTray) {
    Measure m;
    m.column = window->propertiesDock()->width();
    const int trayTop = window->centralWidget()->geometry().bottom() + 1;
    m.tray = window->statusBar()->geometry().top() - trayTop;
    int least = frontTray->minimumSizeHint().height();
    for (const QDockWidget* dock : window->tabifiedDockWidgets(frontTray)) {
        least = std::max(least, dock->minimumSizeHint().height());
    }
    m.trayLeast = least + (m.tray - frontTray->height());
    measureTiles(frontTray, m);
    m.frame = checkFrame(window);
    return m;
}

void saveScreen(MainWindow* window, const QString& outputDirectory, const QString& name) {
    if (outputDirectory.isEmpty() || window->screen() == nullptr) {
        return;
    }
    window->raise();
    window->activateWindow();
    settle();
    window->screen()->grabWindow(window->winId()).save(QDir(outputDirectory).filePath(name));
}

} // namespace

void checkPaintingLayout(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                         QStringList& failures) {
    QAction* paintMode = window->hotkeys()->action(QStringLiteral("paint.mode"));
    auto* sculptTray = window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"));
    auto* paintTray = window->findChild<QDockWidget*>(QStringLiteral("dock.paintTools"));
    if (paintMode == nullptr || sculptTray == nullptr || paintTray == nullptr) {
        failures << QStringLiteral("painting layout: no Paint Mode command or tool tray");
        return;
    }
    PaintController* paint = window->paint();
    QDockWidget* tutorial = window->tutorial()->dock();
    const bool tutorialShown = tutorial->isVisible();
    const QSize savedSize = window->size();
    const bool savedMaximised = window->isMaximized();
    if (savedMaximised) {
        window->showNormal();
        settle();
    }
    VulkanViewport* viewport = window->viewport();
    const Camera savedCamera = viewport->camera();

    struct Target {
        int width;
        int height;
        const char* name;
        bool pictures;
    };
    const Target targets[] = {
        {1920, 1040, "1920 x 1080 at 100 %", true},
        {1280, 690, "1920 x 1080 at 150 %", false},
        {640, 690, "half of 1920 x 1080 at 150 %", true},
    };
    for (const Target& target : targets) {
        const QSize frame = window->frameGeometry().size() - window->size();
        window->resize(QSize(target.width, target.height) - frame);
        settle();
        for (const bool withTutorial : {false, true}) {
            const QString where = QStringLiteral("painting layout %1%2")
                                      .arg(QString::fromLatin1(target.name),
                                           withTutorial ? QStringLiteral(" with the Tutorial") : QString());
            paint->setPaintMode(false);
            window->layoutPresets()->choose(LayoutPresets::Preset::Sculpting);
            tutorial->setVisible(withTutorial);
            settle();
            viewport->frameAll();
            settle();
            const Measure sculpting = measure(window, sculptTray);
            if (target.pictures && !withTutorial) {
                saveScreen(window, outputDirectory, QStringLiteral("sculpting_%1.png").arg(target.width));
            }

            paintMode->trigger(); // Paint Mode, as the user enters it: the Painting layout follows
            settle();
            const Measure painting = measure(window, paintTray);
            if (target.pictures) {
                saveScreen(window, outputDirectory,
                           QStringLiteral("painting%1_%2.png")
                               .arg(withTutorial ? QStringLiteral("_tutorial") : QString())
                               .arg(target.width));
            }
            const int height = window->height();
            notes << QStringLiteral("%1: window %2 x %3; right column %4 sculpting, %5 painting; tray %6 "
                                    "sculpting, %7 painting (least %8); tiles %9 sculpt, %10 paint")
                         .arg(where)
                         .arg(window->width())
                         .arg(height)
                         .arg(sculpting.column)
                         .arg(painting.column)
                         .arg(sculpting.tray)
                         .arg(painting.tray)
                         .arg(painting.trayLeast)
                         .arg(sculpting.tileWidth)
                         .arg(painting.tileWidth);

            if (!paint->paintMode()) {
                failures << QStringLiteral("%1: Paint Mode did not turn paint mode on").arg(where);
            }
            if (painting.column < sculpting.column - 2) {
                failures << QStringLiteral("%1: the right column is %2 wide in Painting, %3 in Sculpting")
                                .arg(where)
                                .arg(painting.column)
                                .arg(sculpting.column);
            }
            const std::pair<const char*, Measure> both[] = {{"Sculpting", sculpting}, {"Painting", painting}};
            for (const auto& [name, m] : both) {
                if (m.tray > height * kTrayShareMost / 100 && m.tray > m.trayLeast + 2) {
                    failures << QStringLiteral("%1: the tool tray is %2 high in %3, more than %4 % of the "
                                               "window (%5) and its least (%6)")
                                    .arg(where)
                                    .arg(m.tray)
                                    .arg(QString::fromLatin1(name))
                                    .arg(kTrayShareMost)
                                    .arg(height)
                                    .arg(m.trayLeast);
                }
                if (!m.frame.isEmpty()) {
                    failures << QStringLiteral("%1: the viewport in %2: %3")
                                    .arg(where, QString::fromLatin1(name), m.frame);
                }
            }
            if (painting.tray > sculpting.tray + 2) {
                failures << QStringLiteral("%1: the tool tray is %2 high in Painting, %3 in Sculpting")
                                .arg(where)
                                .arg(painting.tray)
                                .arg(sculpting.tray);
            }
            // Each tray keeps its own compact cell (tray_layout.h); a stretched row gave ~300 px.
            constexpr int kMostTileWidth = 128;
            if (painting.tileWidth == 0 || sculpting.tileWidth == 0 || painting.tileWidth > kMostTileWidth ||
                sculpting.tileWidth > kMostTileWidth) {
                failures << QStringLiteral("%1: the Paint Tools tiles are %2 wide, the Sculpt Tools tiles %3 "
                                           "(0: not all one width; at most %4)")
                                .arg(where)
                                .arg(painting.tileWidth)
                                .arg(sculpting.tileWidth)
                                .arg(kMostTileWidth);
            }
            constexpr int kMostTileInset = 12; // the tray's margin
            if (painting.tileLeft > kMostTileInset || sculpting.tileLeft > kMostTileInset) {
                failures << QStringLiteral("%1: the first tile is %2 px (paint) and %3 px (sculpt) from the "
                                           "tray's left edge, not left-aligned")
                                .arg(where)
                                .arg(painting.tileLeft)
                                .arg(sculpting.tileLeft);
            }
        }
    }
    paint->setPaintMode(false);
    window->layoutPresets()->choose(LayoutPresets::Preset::Sculpting);
    tutorial->setVisible(tutorialShown);
    viewport->camera() = savedCamera;
    viewport->notifyCameraChanged();
    window->resize(savedSize);
    if (savedMaximised) {
        window->showMaximized();
    }
    settle();
}

} // namespace cumadh::app
