// Narrow windows (QA 2026-10): a window snapped to half of a 1920 x 1080 lab monitor is 960
// logical pixels wide at 100 % scaling and 640 at 150 %. The side panel columns kept their
// width and the viewport took what was left: about 190 px at 1300 px wide (150 %), nothing
// at 1000 px. Now the panels give way (fitDocksToWidth) and their tab bars scroll instead
// of holding the columns as wide as all their tabs (childEvent). layout_checks.h checks both
// half-screen sizes.

#include "app/main_window.h"

#include <QChildEvent>
#include <QDockWidget>
#include <QResizeEvent>
#include <QTabBar>
#include <QTimer>

#include <algorithm>
#include <vector>

namespace cumadh::app {

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    // After the main window's layout has placed the docks at the new size.
    QTimer::singleShot(0, this, &MainWindow::fitDocksToWidth);
}

void MainWindow::childEvent(QChildEvent* event) {
    QMainWindow::childEvent(event);
    // The tab bars of tabbed panels (made by the main window's layout, its direct children, and
    // made again whenever a tab group changes, so set up each as it is polished): with scroll
    // arrows a column can be narrower than all its tabs side by side (the Objects, Layers, Camera
    // and Paint Layers tabs alone took 258 px, Stamps, Stencils and Brush Presets 231). The
    // arrows show only when the tabs do not fit. Labels are never elided: Qt's default cut
    // "Objects" to "Obje…" at 1920 wide and "Sculpt Tools" to "Sc…" in a narrow window (UI
    // overhaul S1 screenshots); whole labels and the arrows read better than guessed words.
    if (event->polished()) {
        if (auto* tabs = qobject_cast<QTabBar*>(event->child())) {
            tabs->setElideMode(Qt::ElideNone);
            tabs->setExpanding(false);
            tabs->setUsesScrollButtons(true);
        }
    }
}

namespace {

// A side column of docked panels: the panel in front (resizing it sets the column's width),
// the column's width and its least width: that of its widest open panel (tabbed behind the
// front one too) or of a tab bar in it, whichever is more.
struct DockColumn {
    QDockWidget* front = nullptr;
    int width = 0;
    int least = 0;
};

std::vector<DockColumn> sideColumns(const QMainWindow* window) {
    std::vector<DockColumn> columns;
    for (const Qt::DockWidgetArea area : {Qt::LeftDockWidgetArea, Qt::RightDockWidgetArea}) {
        DockColumn column;
        for (QDockWidget* dock : window->findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
            if (window->dockWidgetArea(dock) != area || dock->isFloating() ||
                !dock->toggleViewAction()->isChecked()) {
                continue;
            }
            column.least = std::max(column.least, dock->minimumSizeHint().width());
            if (column.front == nullptr && dock->isVisible() && !dock->visibleRegion().isEmpty()) {
                column.front = dock;
                column.width = dock->width();
            }
        }
        if (column.front == nullptr) {
            continue;
        }
        const QRect span = column.front->geometry();
        for (const QTabBar* tabs : window->findChildren<QTabBar*>(Qt::FindDirectChildrenOnly)) {
            const QRect bar = tabs->geometry();
            if (tabs->isVisible() && bar.left() >= span.left() - 2 && bar.right() <= span.right() + 2) {
                column.least = std::max(column.least, tabs->minimumSizeHint().width());
            }
        }
        columns.push_back(column);
    }
    return columns;
}

} // namespace

int MainWindow::dockColumnsSpareWidth() const {
    int spare = 0;
    for (const DockColumn& column : sideColumns(this)) {
        spare += std::max(0, column.width - column.least);
    }
    return spare;
}

void MainWindow::fitDocksToWidth() {
    const QWidget* view = centralWidget();
    if (view == nullptr || isMinimized()) {
        return;
    }
    const int share = std::max(kMinimumViewportWidth, width() * 45 / 100);
    const int deficit = share - view->width();
    if (deficit <= 0) {
        return;
    }
    const std::vector<DockColumn> columns = sideColumns(this);
    const int spare = dockColumnsSpareWidth();
    if (spare <= 0) {
        return; // the viewport has the most the panels can give
    }
    // Each column gives in proportion to what it can spare.
    const int taken = std::min(deficit, spare);
    QList<QDockWidget*> docks;
    QList<int> widths;
    for (const DockColumn& column : columns) {
        const int give = std::max(0, column.width - column.least) * taken / spare;
        docks << column.front;
        widths << column.width - give;
    }
    resizeDocks(docks, widths, Qt::Horizontal);
}

} // namespace cumadh::app
