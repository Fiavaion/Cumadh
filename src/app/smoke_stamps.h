#pragma once

// `cumadh --smoke-stamps [--smoke-output <dir>]`: stamps, stencils and brush presets in the
// real application (MUDBOX_PARITY §5, §8 Q and S; PRD M3), and two UI fixes that came
// with them. Runs from Qt's test locations, with the user's stamp, stencil and preset
// folders emptied first. In order:
//   docks      Objects and Layers form one tab group in the right column with Layers in
//              front (Camera opens there); Stamps, Stencils, Brush Presets and Sculpt Tools
//              another in the tool tray under the viewport, Sculpt Tools in front
//              (layout_presets.h)
//   libraries  the Stamps and Stencils grids (library_view.h) show "None" and every image of
//              the default libraries (assets/), in their order, each with a thumbnail and a
//              decoded image; no warnings
//   keyboard   arrow keys move in the Stamps grid and Enter gives the current brush that
//              stamp (Home and Enter, "None", takes it away); the Properties Stamp button
//              names it with its picture; the grid follows the brush; in the Stencils grid
//              Enter chooses the stencil (smoke_stamps_library.cpp)
//   grid       a tag typed in the search box narrows the grid to the items with that tag,
//              Esc clears it; a favourite (Add to or Remove from Favourites, Ctrl+D) comes
//              first under Favourites and is still there after the store is read again; a
//              choice goes to the front of Recent
//   popups     the Properties Stamp button opens the library as a popup on screen, focused on
//              the stamp in use; Right and Enter choose the next stamp and close it, the focus
//              back on the button; Esc closes it without a change; the Stencil button's
//              popup chooses a stencil, and its Show in Tray brings the Stencils panel forward;
//              the Brush section's preset button loads the preset chosen in its popup
//   drag       S held (the Transform Stencil hotkey, default S, remappable) with a left,
//              middle or right drag moves, turns and scales the stencil by dragStencil's
//              amounts, without sculpting or moving the camera; releasing S disarms it
//   overlay    the stencil is drawn over the viewport; Q (Show Stencil) hides it, giving
//              back the frame without a stencil, and shows it again
//   strokes    end to end through the panels and the stroke worker: a black user stamp
//              (added through the user folder) moves nothing, "None" moves the surface;
//              a black stencil shown moves nothing, hidden it does not act
//   presets    Save Current Brush… (the panel's button and its name dialog) writes the
//              preset to the user library; after changing the brush, Enter on its row
//              loads it back, equal; a fresh read of the folder holds it; Export… then
//              Import… round-trips a default preset; Delete removes it and its file
//   check boxes  a selected row's visibility check box in the Objects and Layers panels
//              shows its checked state (check_box_checks.h)
//   sizes      at 1366 x 768 and 1920 x 1080 the Layers list shows at least four rows and
//              the Stamps grid at least 12 pictures without scrolling (window grabs saved with
//              --smoke-output: docks_*.png with Sculpt Tools in front, stamps_tray_*.png with
//              Stamps in front; popup_stamp.png of the open popup)
// Fails on any Vulkan validation error.

#include "app/smoke_test.h"
#include "core/math/vec.h"
#include "render/renderer.h"
#include "sculpt/stencil.h"

#include <QObject>
#include <QString>
#include <QStringList>

#include <vector>

namespace cumadh::app {

class MainWindow;

class StampsSmokeTest final : public QObject {
    Q_OBJECT

  public:
    StampsSmokeTest(MainWindow* window, const QString& outputDirectory);

    // Starts the run. Calls QCoreApplication::exit with a SmokeResult.
    void start();

  private:
    void run();
    bool load();
    void checkDocks();
    void checkLibraries();
    // smoke_stamps_library.cpp
    void checkKeyboardSelection();
    void checkLibraryGrid();
    void checkPopups();
    void checkStencilDrag();
    void checkStencilKeyboard(const sculpt::StencilPlacement& dragged);
    void checkOverlay();
    void checkStrokes();
    void checkPresets();
    void checkCheckBoxes();
    void checkSizes();

    // A stroke across the sphere; returns whether the level's positions changed.
    bool strokeMoves();
    void pressKey(int key);
    void releaseKey(int key);
    void mouseDrag(Qt::MouseButton button, Vec2 from, Vec2 to);
    bool waitFrames(int frames, int timeoutMs);
    std::vector<render::Rgb8> frame(const QString& name);
    void check(bool ok, const QString& what);
    void finish();

    MainWindow* m_window;
    QString m_outputDirectory;
    QString m_scratch; // images the test writes
    int m_timestamp = 0;
    QStringList m_failures;
    QStringList m_notes;
};

} // namespace cumadh::app
