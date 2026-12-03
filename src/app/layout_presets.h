#pragma once

// MUDBOX_PARITY §1 "Layout presets: Sculpting, Painting, Custom; saveable" and the shell's dock
// arrangement (docs/design/ui-overhaul.md, option A, slice S1).
//
// The built-in presets are made in code, never from a stored blob, so they cannot go stale:
//   - the tool tray: one tab group in the bottom dock area, full width under the viewport (§1
//     "tool trays (bottom)"): Sculpt Tools, Paint Tools, Stamps, Stencils, Brush Presets,
//     Material (the falloff curves are the Properties panel's, slice S2);
//   - the right column, full height, split top to bottom: Properties (§1 "Properties (right)",
//     the active tool's settings) alone at the top; the Tutorial, while it runs, in a place of
//     its own under it, so the panels its steps name are never behind it (S1's screenshots: tabbed
//     with Layers, the step "in the Layers panel, click New" hid Layers); then Layers, Paint Layers and
//     Objects in one tab group, where Camera, Lights, Viewport Filters, UV Layout and Tablet Diagnostics
//     also open (closed by default);
//   - no left column.
// Sculpting puts Sculpt Tools and Layers in front; Painting puts Paint Tools and Paint Layers
// in front and opens the Material panel in the tray. Both give the tray the same share of the
// height, tab bar included, and the right column the same width (340 px where the window allows;
// a mode switch keeps a column the user widened), so Paint Mode moves neither viewport edge
// (2026-12-03: the Painting tray took 40 % of the window and its column was squeezed).
// Every tab bar is above its panels (MainWindow sets QTabWidget::North): the tab clicked is next
// to the panel it shows.
//
// Custom is a QMainWindow::saveState() blob the user saved (Windows > Layout > Save Layout as
// Custom). Entering paint mode applies Painting and leaving it Sculpting, unless Custom is
// chosen. Reset Layout applies the chosen preset again (Sculpting when Custom is chosen).
//
// Persistence (restoreSaved, saveOnQuit): the chosen preset, the Custom blob and the window's
// last dock state are kept in preferences.ini (app_settings.h), the store for small remembered
// choices, which follows `--profile` and the test locations of scripted runs. Every blob carries
// kStateVersion: a blob from another version, or a damaged one, is refused by restoreState and
// the window falls back to the Sculpting preset. Scripted runs call neither function, so every
// smoke test starts from the built-in Sculpting preset whatever an earlier run saved.

#include <QObject>
#include <QString>

#include <functional>
#include <vector>

class QAction;
class QActionGroup;
class QDockWidget;
class QMainWindow;
class QMenu;

namespace cumadh::app {

class LayoutPresets final : public QObject {
    Q_OBJECT

  public:
    // Bump when a dock is added, removed or renamed: older saved layouts then fall back to the
    // Sculpting preset instead of restoring a partial window.
    static constexpr int kStateVersion = 3; // 2: Properties added, Falloff removed (S2); 3: Viewport Filters

    enum class Preset { Sculpting, Painting, Custom };

    // The panels the presets place (every one has a stable objectName, which saveState needs).
    struct Docks {
        // The tool tray, in tab order.
        QDockWidget* sculptTools = nullptr;
        QDockWidget* paintTools = nullptr;
        QDockWidget* stamps = nullptr;
        QDockWidget* stencils = nullptr;
        QDockWidget* brushPresets = nullptr;
        QDockWidget* material = nullptr;
        // The right column: Properties on top, the Tutorial under it, then the tab group.
        QDockWidget* properties = nullptr;
        QDockWidget* tutorial = nullptr;
        // The right column's tab group, in tab order.
        QDockWidget* layers = nullptr;
        QDockWidget* paintLayers = nullptr;
        QDockWidget* objects = nullptr;
        // Also in the tab group, closed unless opened.
        QDockWidget* camera = nullptr;
        QDockWidget* lights = nullptr;
        QDockWidget* viewportFilters = nullptr;
        QDockWidget* uvLayout = nullptr;
        QDockWidget* tablet = nullptr;

        std::vector<QDockWidget*> tray() const;
        std::vector<QDockWidget*> column() const; // the right column's tab group
    };

    // Registers a remappable command (MainWindow::addCommand): menu, id, text, default key, tip.
    using CommandFactory =
        std::function<QAction*(QMenu*, const QString&, const QString&, const QString&, const QString&)>;

    // Arranges `window`'s docks as the Sculpting preset.
    LayoutPresets(QMainWindow* window, const Docks& docks);

    // Windows > Layout: Sculpting, Painting, Custom (one checked), Save Layout as Custom, Reset Layout.
    void addCommands(QMenu* windowsMenu, const CommandFactory& addCommand);

    Preset chosen() const { return m_chosen; }
    // Applies `preset` and makes it the chosen one. Custom with no readable saved layout says so
    // (message) and keeps the current choice.
    void choose(Preset preset);
    // The window's dock arrangement now becomes the Custom layout, and is chosen.
    void saveCustom();
    // Applies the chosen preset again from code (Sculpting when Custom is chosen), with only its
    // own panels open.
    void reset();
    // Paint mode entered or left: Painting or Sculpting, unless Custom is chosen.
    void followMode(bool painting);

    // Normal runs only: the saved choice, Custom layout and last window state (the Sculpting preset
    // if there is none or it cannot be restored). Turns on saveOnQuit.
    void restoreSaved();
    // Writes the choice and the window state, after restoreSaved.
    void saveOnQuit() const;

    // Tells whether the tutorial is running: a restored layout keeps the Tutorial panel open only
    // then (without a tutorial its Back and Skip do nothing).
    void setTutorialRunning(std::function<bool()> running) { m_tutorialRunning = std::move(running); }

    // Settings keys (preferences.ini).
    static QString presetKey();
    static QString customKey();
    static QString windowKey();

  signals:
    void message(const QString& text);

  private:
    // Places every dock as `preset` (Sculpting or Painting) does. With `closeOthers`, the panels
    // that are not the preset's own (Camera, Lights, Viewport Filters, UV Layout, Tablet Diagnostics, and
    // Material in Sculpting) close; otherwise they stay as the user left them, and a panel that floats stays
    // floating where it is (a second monitor). The Tutorial panel is the tutorial's to open and close.
    void arrange(Preset preset, bool closeOthers);
    // Shares the right column's height out: most to Properties, then the Tutorial (when shown) and
    // the tab group.
    void balanceColumn();
    // The tool tray (`frontTray` in front) at its preset share of the height and the right
    // column at `column` wide, as far as the window allows. Only while both are docked in place.
    void fitTrayAndColumn(QDockWidget* frontTray, int column);
    bool restoreCustom();
    // After a restoreState: the Tutorial panel is the tutorial's, so it closes unless one runs.
    void hideIdleTutorial();
    void syncActions();

    QMainWindow* m_window;
    Docks m_docks;
    Preset m_chosen = Preset::Sculpting;
    bool m_persist = false;
    std::function<bool()> m_tutorialRunning;
    int m_arrangement = 0; // counts arrange() calls: a deferred fit applies to the latest only
    QActionGroup* m_group = nullptr;
    QAction* m_actions[3] = {nullptr, nullptr, nullptr}; // by Preset
};

} // namespace cumadh::app
