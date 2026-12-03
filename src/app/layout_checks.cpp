#include "app/layout_checks.h"

#include "app/dock_panels.h"
#include "app/help/tutorial_controller.h"
#include "app/help/tutorial_dock.h"
#include "app/layout_presets.h"
#include "app/main_window.h"
#include "app/properties_dock.h"
#include "app/shell_layout_checks.h"
#include "app/status_checks.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QPixmap>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace cumadh::app {
namespace {

void settle() {
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < 300) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    // Qt retires the tab bars of dock groups that Reset Layout breaks up with deleteLater, which a
    // nested processEvents never runs (shell_layout_checks.cpp).
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

// "Sculpt Tools 180 (least 150)" for each docked panel in view.
QString dockWidths(MainWindow* window) {
    QStringList parts;
    for (QDockWidget* dock : window->findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
        if (dock->isVisible() && !dock->isFloating() && !dock->visibleRegion().isEmpty()) {
            parts << QStringLiteral("%1 %2 (least %3)")
                         .arg(dock->windowTitle())
                         .arg(dock->width())
                         .arg(dock->minimumSizeHint().width());
        }
    }
    return parts.join(QStringLiteral(", "));
}

// The Sculpt Tools brush buttons wholly in view, of all of them (the tray reflows to fewer
// columns and more rows in a narrow column: tray_layout.h).
std::pair<int, int> brushButtonsInView(MainWindow* window) {
    int inView = 0;
    int all = 0;
    if (auto* tools = window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"))) {
        for (QToolButton* button : tools->findChildren<QToolButton*>()) {
            if (button->defaultAction() != nullptr &&
                button->defaultAction()->objectName().startsWith(QStringLiteral("brush."))) {
                ++all;
                // Wholly visible, and inside its tray: a button laid out past a squeezed tray's
                // bottom is drawn over by the settings below it (QA 2026-10 re-check).
                const QWidget* tray = button->parentWidget();
                const bool inside = tray != nullptr && tray->rect().contains(button->geometry()) &&
                                    tray->visibleRegion().boundingRect().contains(button->geometry());
                inView +=
                    button->isVisible() && inside && button->visibleRegion().boundingRect() == button->rect()
                        ? 1
                        : 0;
            }
        }
    }
    return {inView, all};
}

} // namespace

void checkNarrowWindows(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                        QStringList& failures) {
    const QString where = QStringLiteral("narrow window");
    const QSize savedSize = window->size();
    const bool savedMaximised = window->isMaximized();
    if (savedMaximised) {
        window->showNormal();
        settle();
    }
    struct Target {
        int width;
        int height;
        const char* name;
        const char* file;
    };
    // From the size the installed app opens at on a 2560 x 1440 screen at 150 %: the panels'
    // heights are shared out from there.
    window->resize(1295, 919);
    settle();
    const Target targets[] = {
        {960, 1040, "half of 1920 x 1080 at 100 %", "layout_half_100.png"},
        {640, 690, "half of 1920 x 1080 at 150 %", "layout_half_150.png"},
    };
    for (const Target& target : targets) {
        // The frame (title bar and borders) is part of the half screen the window snaps to.
        const QSize frame = window->frameGeometry().size() - window->size();
        window->resize(QSize(target.width, target.height) - frame);
        settle();
        const int outer = window->frameGeometry().width();
        const int viewport = window->centralWidget()->width();
        const int spare = window->dockColumnsSpareWidth();
        const QString panels = dockWidths(window);
        const auto [brushesInView, brushes] = brushButtonsInView(window);
        notes << QStringLiteral("%1 %2 (%3 x %4): window %5 wide, viewport %6; panels %7; %8 of %9 brush "
                                "buttons in view")
                     .arg(where, QString::fromLatin1(target.name))
                     .arg(target.width)
                     .arg(target.height)
                     .arg(outer)
                     .arg(viewport)
                     .arg(panels)
                     .arg(brushesInView)
                     .arg(brushes);
        checkToolSummaryFits(window, QStringLiteral("%1 %2").arg(where, QString::fromLatin1(target.name)),
                             notes, failures);
        if (brushes == 0 || brushesInView != brushes) {
            failures << QStringLiteral("%1 %2: %3 of %4 Sculpt Tools brush buttons in view")
                            .arg(where, QString::fromLatin1(target.name))
                            .arg(brushesInView)
                            .arg(brushes);
        }
        if (outer > target.width + 1) {
            failures << QStringLiteral("%1: the window cannot be made %2 wide (%3), it stays %4 wide")
                            .arg(where)
                            .arg(target.width)
                            .arg(QString::fromLatin1(target.name))
                            .arg(outer);
        }
        // The viewport's share, or all the panels can give (their columns at their least
        // widths); 2 pixels for rounding.
        const int share = std::max(MainWindow::kMinimumViewportWidth, window->width() * 45 / 100);
        if ((viewport < share - 2 && spare > 2) || viewport < MainWindow::kViewportFloor) {
            failures << QStringLiteral("%1 %2: the viewport is %3 wide, less than %4, while the panels could "
                                       "give %5 more (%6)")
                            .arg(where, QString::fromLatin1(target.name))
                            .arg(viewport)
                            .arg(share)
                            .arg(spare)
                            .arg(panels);
        }
        for (const QString& tab : elidedDockTabs(window)) {
            failures
                << QStringLiteral("%1 %2: the dock tab %3").arg(where, QString::fromLatin1(target.name), tab);
        }
        // The Tutorial, shown, in its own place between Properties and Layers (layout_presets.h):
        // the three on screen, each tall enough to use.
        QDockWidget* tutorial = window->tutorial()->dock();
        QDockWidget* properties = window->propertiesDock();
        // The panel in front of the Layers group (Qt moves the others off screen).
        QDockWidget* layers = window->findChild<QDockWidget*>(QStringLiteral("dock.layers"));
        for (QDockWidget* dock : window->tabifiedDockWidgets(layers)) {
            if (!panelOnScreen(layers) && panelOnScreen(dock)) {
                layers = dock;
            }
        }
        const bool tutorialShown = tutorial->isVisible();
        tutorial->show();
        settle();
        // As the preset shares the column out at this size (Qt scales whatever split the checks
        // before left): Reset Layout.
        window->layoutPresets()->reset();
        settle();
        notes << QStringLiteral("%1 %2 with the Tutorial: Properties %3 high, Tutorial %4, %5 %6")
                     .arg(where, QString::fromLatin1(target.name))
                     .arg(properties->height())
                     .arg(tutorial->height())
                     .arg(layers->windowTitle())
                     .arg(layers->height());
        constexpr int kLeastUsableHeight = 80;
        for (QDockWidget* dock : {properties, tutorial, layers}) {
            if (!panelOnScreen(dock) || dock->height() < kLeastUsableHeight) {
                failures << QStringLiteral("%1 %2: with the Tutorial shown, %3 is %4 high or off screen")
                                .arg(where, QString::fromLatin1(target.name), dock->windowTitle())
                                .arg(dock->height());
            }
        }
        // The picture with the Tutorial in its place, as the preset shares the column out.
        if (!outputDirectory.isEmpty()) {
            window->grab().save(QDir(outputDirectory).filePath(QString::fromLatin1(target.file)));
        }
        tutorial->setVisible(tutorialShown);
        settle();
    }
    window->resize(savedSize);
    if (savedMaximised) {
        window->showMaximized();
    }
    settle();
}

} // namespace cumadh::app
