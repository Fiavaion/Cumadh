#pragma once

// The Painting layout against the Sculpting one (MUDBOX_PARITY §1 layout presets;
// layout_presets.h), run by `cumadh --smoke-nav` with the other UI checks (smoke_ui_checks.h).
// UI overhaul fix 2026-12-03: after Paint Mode the right column was squeezed to about 290 px,
// the tool tray took about 40 % of the window, the seven Paint Tools tiles were stretched to
// about 300 px each, and the swapchain changed size twice during the switch. At 1920 x 1040
// (1920 x 1080 at 100 %), 1280 x 690 (1920 x 1080 at 150 %) and 640 x 690 (half of it), with
// the Tutorial shown and without, Sculpting then Paint Mode:
//   - the right column (Properties) is at least as wide in Painting as in Sculpting;
//   - the tool tray is at most kTrayShareMost of the window's height, or its least height (that
//     of its tallest panel: Qt's floor for a tab group), and no taller in Painting than in Sculpting;
//   - every Paint Tools tile is as wide as a Sculpt Tools tile, and the first sits at the tray's
//     left edge (tiles are not stretched across the row);
//   - after the switch the viewport's frame is the viewport's size and shows the mesh (not a
//     black or empty frame).
// The sizes are in the notes. With an output folder, the window as the screen shows it (the
// viewport included, which QWidget::grab cannot capture) is saved at 1920 and 640 wide as
// sculpting_<width>.png, painting_<width>.png and painting_tutorial_<width>.png. The window is
// left in sculpt mode, the Tutorial as it was, at its size, with the Sculpting layout.

#include <QString>
#include <QStringList>

namespace cumadh::app {

class MainWindow;

// The tool tray's most share of the window's height, in percent.
inline constexpr int kTrayShareMost = 30;

void checkPaintingLayout(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                         QStringList& failures);

} // namespace cumadh::app
