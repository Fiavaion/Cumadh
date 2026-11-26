#pragma once

// Freeze (mask) in the app (MUDBOX_PARITY §7 "Freeze: paintable mask; ... invert, clear,
// freeze border of level, freeze by curvature (should); frozen shown as blue overlay with
// adjustable opacity"; PRD M3; ADR-014): the Mesh > Freeze menu and the overlay's display
// settings. Painting is the Freeze brush's (Sculpt menu and Sculpt Tools panel; the
// stroke controller turns Ctrl and Shift into erase, smooth and invert).
//
// Commands, on the object the level commands act on (LevelController::targetObject), at
// its shown level (level 0 included: the base has a mask too):
//   Invert Freeze, Clear Freeze, Freeze by Curvature… (asks for the relative curvature,
//   core/mesh/freeze_mask.h), Freeze Border: undo commands
//   (core/undo/freeze_commands.h) run through LevelController::runLayerCommand, on the
//   level worker under the mesh lock with their GPU patch, then on the history. Like
//   every mesh job they are refused while a stroke, level command, undo or redo runs.
//   Show Freeze (a toggle) and Freeze Overlay Opacity… change only the display.
// Every command is in the hotkey table (Preferences) without a default key: §8 lists
// none for them (§7's Ctrl+F is "freeze from selection", and Cumadh has no selection yet).

#include <QObject>
#include <QString>

#include <cstddef>
#include <cstdint>

class QAction;
class QMenu;
class QWidget;

namespace cumadh {
enum class FreezeOperation : uint8_t;
}

namespace cumadh::app {

class HotkeyManager;
class LevelController;
class VulkanViewport;

class FreezeController final : public QObject {
    Q_OBJECT

  public:
    static constexpr double kDefaultCurvature = 4.0;

    // Adds the Freeze submenu to `meshMenu` and registers its commands with `hotkeys`.
    // `dialogParent` parents the curvature and opacity dialogs.
    FreezeController(VulkanViewport* viewport, LevelController* levels, QMenu* meshMenu,
                     HotkeyManager* hotkeys, QWidget* dialogParent, QObject* parent);

    bool showFreeze() const;
    void setShowFreeze(bool show);
    int overlayOpacityPercent() const { return m_opacityPercent; }
    void setOverlayOpacityPercent(int percent);

    void invert();
    void clear();
    // Asks for the threshold, then freezes by curvature.
    void freezeByCurvature();
    void freezeByCurvature(double threshold);
    void freezeBorder();

  signals:
    // Show Freeze or the overlay opacity changed (render::DisplayOptions).
    void displayChanged();
    void message(const QString& text);

  private:
    void run(FreezeOperation operation, double threshold, const QString& done);
    void askOpacity();

    VulkanViewport* m_viewport;
    LevelController* m_levels;
    QWidget* m_dialogParent;
    QAction* m_showAction = nullptr;
    int m_opacityPercent = 60;
    double m_lastCurvature = kDefaultCurvature;
};

} // namespace cumadh::app
