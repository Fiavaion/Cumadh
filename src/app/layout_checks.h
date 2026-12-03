#pragma once

// The main window snapped to half of a 1920 x 1080 lab monitor, run by `cumadh --smoke-nav` with
// the other UI checks (smoke_ui_checks.h). QA 2026-10: at 1300 px wide at 150 % the viewport
// was about 190 px wide, and at 1000 px it vanished, because the side panels kept their full
// width. Half a 1920 x 1080 screen is 960 x 1040 logical pixels at 100 % scaling and 640 x 690
// at 150 % (the window frame included). At each size the window must take that width and the
// viewport must have its share (MainWindow::kMinimumViewportWidth, or 45 % of the window),
// unless every side column is already at its least width, and never less than
// MainWindow::kViewportFloor (main_window_layout.cpp). At each size every Sculpt Tools brush
// button is in view, no dock tab label is elided (shell_layout_checks.h elidedDockTabs), and
// with the Tutorial shown, Properties, the Tutorial and Layers are all on screen and at least
// 80 px high (the Tutorial's own place in the right column, layout_presets.h). The sizes found
// are in the notes; with an output folder, a picture of the window at each size, Tutorial
// shown and the layout reset, is saved there.

#include <QString>
#include <QStringList>

namespace cumadh::app {

class MainWindow;

void checkNarrowWindows(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                        QStringList& failures);

} // namespace cumadh::app
