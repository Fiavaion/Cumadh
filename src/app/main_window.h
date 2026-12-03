#pragma once

#include "app/preferences/app_preferences.h"
#include "core/scene/camera.h"
#include "sculpt/alpha_library.h"

#include <QMainWindow>
#include <QPointer>

#include <vector>

class QAction;
class QDockWidget;
class QLabel;
class QMenu;
class QVulkanInstance;

namespace cumadh::render {
struct DisplayOptions;
}

namespace cumadh::app {

class AlphaShelf;
class AutosaveController;
class BrushDock;
class BrushPresets;
class CameraDock;
class DisplacementImportController;
class ExportController;
class RemeshController;
class CommandSearch;
class ExtractMapsController;
class FreezeController;
class GuideController;
class HelpBrowser;
class HotkeyManager;
class LayerController;
class LayersDock;
class LayoutPresets;
class LevelController;
class LightingController;
class LightsDock;
class MaterialController;
class MaterialDock;
class ObjectsDock;
class PaintController;
class PaintLayersDock;
class PaintToolsDock;
class PointerInputRecorder;
class LibraryPopup;
class LibraryView;
class PresetDock;
class PropertiesDock;
class ProjectController;
class QuickPopup;
class RecoveryDialog;
class RecoverySession;
struct RecoveryCandidate;
class StampDock;
class StencilController;
class StencilDock;
class StrokeController;
class SymmetryController;
class TabletDock;
class ToolSummary;
class TutorialController;
class UvController;
class UvLayoutDock;
class ViewModesController;
class ViewportFiltersDock;
class ViewportNavigator;
class VulkanViewport;

// The application shell: the Vulkan viewport, the File, Edit, Mesh, Sculpt, Paint, View,
// Windows and Help menus, the panels (docks) and a status bar that also shows the current
// object's subdivision level.
//
// Dock layout (arrangeDocks, layout_presets.h; MUDBOX_PARITY §1): the tool tray, one tab
// group in the bottom area under the viewport (Sculpt Tools, Paint Tools, Stamps, Stencils,
// Brush Presets, Material), and the right column, full height: Properties (the active tool's
// settings, properties_dock.h) on top, the Tutorial under it while it runs, then Layers, Paint
// Layers and Objects as tabs (Camera, Lights, UV Layout and Tablet Diagnostics open there). Tab
// bars are above their panels and show whole labels (childEvent). Windows > Layout chooses Sculpting,
// Painting or Custom; every panel stays one Windows menu command away. In a narrow window the right column
// gives way to the viewport (main_window_layout.cpp): its tab bar scrolls, wide panels scroll sideways and
// the Sculpt Tools tray reflows.
//
// Every command is a QAction with a stable object name (e.g. "view.wireframe")
// registered with the hotkey system (hotkeys.h), which owns its shortcut, so every
// hotkey is remappable in Preferences.
//
// Background work and shutdown (ARCHITECTURE §7, ADR-011): the stroke worker and the
// level controller's jobs write the scene the viewport shows. Closing the window, and
// destroying it, first ends and joins them (stopBackgroundWork), so no worker outlives
// the objects it reports to, whatever order Qt destroys the children in. A new scene
// (Import; New and Open later) is refused while a stroke, a level command, an undo or a
// redo is in flight: it would clear the history that job is using. The Import command
// is disabled meanwhile, as the level commands are.
class MainWindow final : public QMainWindow {
    Q_OBJECT

  public:
    // Narrow windows (main_window_layout.cpp; QA 2026-10: half-screen windows on 1920 x 1080
    // lab monitors, where the viewport vanished): the side panels give way so the viewport
    // keeps at least this many logical pixels, or 45 % of the window if more, as far as the
    // panels' least widths allow. It never goes below kViewportFloor, which leaves a window
    // half a 1920 x 1080 screen at 150 % (640 logical pixels) room for both panel columns.
    static constexpr int kMinimumViewportWidth = 320;
    static constexpr int kViewportFloor = 240;
    // How much narrower the side panel columns can still be made, in logical pixels.
    int dockColumnsSpareWidth() const;

    explicit MainWindow(QVulkanInstance* vulkan);
    // stopBackgroundWork(), before any child is destroyed.
    ~MainWindow() override;

    VulkanViewport* viewport() const { return m_viewport; }
    ViewportNavigator* navigator() const { return m_navigator; }
    HotkeyManager* hotkeys() const { return m_hotkeys; }
    PointerInputRecorder* pointerInput() const { return m_pointerInput; }
    TabletDock* tabletDock() const { return m_tabletDock; }
    ObjectsDock* objectsDock() const { return m_objectsDock; }
    PropertiesDock* propertiesDock() const { return m_propertiesDock; }
    LevelController* levels() const { return m_levels; }
    StrokeController* strokes() const { return m_strokes; }
    SymmetryController* symmetry() const { return m_symmetry; }
    LayerController* layers() const { return m_layerController; }
    FreezeController* freeze() const { return m_freeze; }
    LayersDock* layersDock() const { return m_layersDock; }
    AlphaShelf* stamps() const { return m_stamps; }
    AlphaShelf* stencils() const { return m_stencils; }
    StencilController* stencil() const { return m_stencil; }
    BrushPresets* brushPresets() const { return m_brushPresets; }
    StampDock* stampDock() const { return m_stampDock; }
    StencilDock* stencilDock() const { return m_stencilDock; }
    PresetDock* presetDock() const { return m_presetDock; }
    LightingController* lighting() const { return m_lighting; }
    MaterialController* materials() const { return m_materials; }
    MaterialDock* materialDock() const { return m_materialDock; }
    LightsDock* lightsDock() const { return m_lightsDock; }
    // main_window_view_modes.cpp: the matcap and viewport filters, and their panel (ADR-035).
    ViewModesController* viewModes() const { return m_viewModes; }
    ViewportFiltersDock* viewportFiltersDock() const { return m_viewportFiltersDock; }
    PaintController* paint() const { return m_paint; }
    PaintToolsDock* paintToolsDock() const { return m_paintToolsDock; }
    PaintLayersDock* paintLayersDock() const { return m_paintLayersDock; }
    ProjectController* project() const { return m_project; }
    ExtractMapsController* extractMaps() const { return m_extractMaps; }
    DisplacementImportController* displacementImport() const { return m_displacementImport; }
    RemeshController* remesh() const { return m_remesh; }
    GuideController* guides() const { return m_guides; }
    ExportController* exporter() const { return m_export; }
    UvController* uv() const { return m_uv; }
    UvLayoutDock* uvLayoutDock() const { return m_uvLayoutDock; }
    // Windows > Layout (layout_presets.h). main.cpp restores the saved layout in normal runs.
    LayoutPresets* layoutPresets() const { return m_layoutPresets; }
    // main_window_quick.cpp: Sculpt > Quick Brush Settings (quick_popup.h) and Help > Find Command
    // (command_search.h), each while it is open (else null).
    QuickPopup* quickPopup() const;
    CommandSearch* commandSearch() const;
    QLabel* levelIndicator() const { return m_levelIndicator; }
    // main_window_status.cpp: the status bar's tool line (status_bar.h).
    ToolSummary* toolSummary() const { return m_toolSummary; }
    AutosaveController* autosave() const { return m_autosave; }
    RecoveryDialog* recoveryDialog() const; // while it is shown

    // main_window_recovery.cpp (PRD M6, ADR-028): autosave into `session`'s folders, and
    // offer, once the window is up, what crashed sessions left (RecoveryDialog). `session`
    // (not owned) outlives the window's background work. Without a call there is no
    // autosave (scripted runs).
    void startSession(RecoverySession* session);
    // Whether the session found copies a crashed session left, so the recovery prompt is
    // coming (then the first-run tutorial waits for the next launch).
    bool recoveryPending() const;

    // main_window_help.cpp: the tutorial and the user guide window (null until first shown).
    TutorialController* tutorial() const { return m_tutorial; }
    HelpBrowser* helpBrowser() const { return m_helpBrowser; }
    // Shows `page` of the user guide (a file name in the docs folder, docs_locator.h).
    void showHelp(const QString& page);

    // The tablet API in effect (platform::activeTabletApi()), shown in the Tablet
    // Diagnostics panel.
    void setTabletApiInUse(platform::TabletApi api);

    // Applies navigation preferences (scheme, tumble on object, wheel target).
    void applyNavigationPreferences(const NavigationPreferences& preferences);

    // Reads a mesh file (format chosen by extension, io/import.h) and shows its objects
    // in place of the current scene, combined into one mesh if the saved import option
    // says so (File > Import asks and saves it). Returns false and sets `error`
    // (user-readable) on failure, or if a job is in flight (sceneChangeRefused).
    bool importMeshFile(const QString& path, QString* error);

    // Why the scene may not be replaced now (a stroke, level command, undo or redo is in
    // flight), or an empty string if it may.
    QString sceneChangeRefused() const;

    // Ends a stroke in progress and waits for the stroke worker and any level job to
    // finish (recording their undo entries); nothing starts afterwards. Idempotent.
    void stopBackgroundWork();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    // main_window_layout.cpp: narrow windows (kMinimumViewportWidth).
    void resizeEvent(QResizeEvent* event) override;
    void childEvent(QChildEvent* event) override;

  private:
    // Tab out of the viewport window into the panels (eventFilter).
    void focusNextWidgetFromViewport(bool backward);
    void createMenus();
    void createMeshMenu();
    void createSculptMenu();
    void updateHistoryActions();
    void updateSceneActions();
    void createViewMenu();
    void updateLevelIndicator();
    // main_window_status.cpp: the tool line left of the level indicator, kept up to date from the
    // controllers it reads.
    void createToolSummary();
    void updateToolSummary();
    void createCameraMenus(QMenu* viewMenu);
    // main_window_alphas.cpp: the stamp and stencil libraries, the stencil, brush presets
    // and their panels and commands (MUDBOX_PARITY §5, PRD M3).
    void createAlphaPanels(QMenu* sculptMenu);
    // main_window_materials.cpp: View > Lit Shading and the Material and Lights panels
    // (MUDBOX_PARITY §9, §10, PRD M4, ADR-018).
    void createMaterialPanels(QMenu* viewMenu);
    // main_window_view_modes.cpp: View > Shading (Matcap, Lit, Flat), View > Matcap and
    // View > Viewport Filters, and the Viewport Filters panel (MUDBOX_PARITY §1, §10, ADR-035).
    // Called by createMaterialPanels once the lighting controller exists; sets m_litAction.
    void createViewModeMenus(QMenu* viewMenu);
    // main_window_paint.cpp: the Paint menu, the Paint Tools and Paint Layers panels
    // (MUDBOX_PARITY §7, §9, PRD M4, ADR-019). After the material panels.
    void createPaintPanels(QMenu* viewMenu);
    // main_window_alphas.cpp: the Properties panel (properties_dock.h). After the paint panels.
    void createPropertiesPanel();
    // The Stamp or Stencil thumbnail button of the Properties panel: the stamp or stencil library
    // as a popup at the button (library_popup.h), with Show in Tray for the full panel.
    // `anchor`: the button the popup opens at (default: the Properties panel's).
    void chooseAlpha(sculpt::AlphaKind kind, QWidget* anchor = nullptr);
    // The Brush section's preset button: the brush presets as a popup at the button.
    void choosePreset();
    // Opens `source`'s library as a popup at `anchor`; its Show in Tray shows `dock`.
    LibraryPopup* openLibraryPopup(const LibraryView& source, QDockWidget* dock, const QString& title,
                                   QWidget* anchor);
    // main_window_project.cpp: File > New, Open, Open Recent, Save, Save As and Export, and
    // Mesh > Extract Texture Maps (MUDBOX_PARITY §1, §6, §12, ADR-020, ADR-021).
    void createProjectCommands(QMenu* fileMenu);
    // main_window_uv.cpp: Mesh > UV (Auto UV and its painted controls) and the UV Layout
    // panel (PRD M5, ADR-025). After the paint panels (Auto UV asks before replacing UVs
    // under paint).
    void createUvPanels();
    // main_window_guides.cpp: Mesh > Guide Curves (Cumadh extension, PRD M5, ADR-026). After the
    // paint panels (drawing curves and painting exclude each other).
    void createGuideCommands(QMenu* meshMenu);
    // main_window_help.cpp: the Help menu (User Guide, Hotkeys, Start Tutorial) and the
    // tutorial (PRD M6, ADR-030). After createMenus, before arrangeDocks.
    void createHelpMenu();
    // main_window_quick.cpp: Sculpt > Quick Brush Settings (Shift+Space) and its popup at the
    // pointer; Help > Find Command (F3) and its popup (docs/design/ui-overhaul.md option A).
    QAction* createQuickPopupCommand(QMenu* sculptMenu);
    QAction* createFindCommand(QMenu* helpMenu);
    void openQuickPopup();
    void openCommandSearch();
    // Where the keyboard focus goes back to when a popup closes: the focused control, or the
    // viewport when it had the focus (or nothing did).
    QWidget* focusToReturnTo() const;
    // Windows > <panel> (show, bring to the front, focus) and Windows > Close Panel:
    // dock_panels.h. In main_window_alphas.cpp with the dock arrangement.
    void addPanelCommands(QMenu* windowsMenu);
    // The layout presets' arrangement and Windows > Layout (layout_presets.h). After createHelpMenu.
    void arrangeDocks();
    // main_window_layout.cpp: shrinks the side panel columns, each no narrower than its
    // panels allow, until the viewport has its share (kMinimumViewportWidth).
    void fitDocksToWidth();
    QAction* addCommand(QMenu* menu, const QString& id, const QString& text, const QString& defaultShortcut,
                        const QString& statusTip);
    void importMeshWithDialog();
    QMenu* createStarterMenu(QMenu* fileMenu);
    void openStarter(const QString& path);
    void showPreferences();
    // main_window_recovery.cpp.
    // Whether the preferences file was written.
    bool applyAutosavePreferences(const AutosavePreferences& preferences);
    void offerRecovery();
    void recover(const RecoveryCandidate& candidate);
    void syncDisplayOptions();
    // The freeze overlay's part of the display options, from the Freeze menu (ADR-014).
    void applyFreezeDisplay(render::DisplayOptions& options) const;
    // Applies it to the viewport now (at start-up, on a Freeze menu change, on a new scale).
    void refreshFreezeDisplay();
    void syncProjectionAction();
    void setOrthographicView(ViewAxis axis);
    void showRenderError(const QString& message);

    VulkanViewport* m_viewport; // owned by its window container
    ViewportNavigator* m_navigator = nullptr;
    HotkeyManager* m_hotkeys = nullptr;
    CameraDock* m_cameraDock = nullptr;
    ObjectsDock* m_objectsDock = nullptr;
    PointerInputRecorder* m_pointerInput = nullptr;
    TabletDock* m_tabletDock = nullptr;
    LevelController* m_levels = nullptr;
    StrokeController* m_strokes = nullptr;
    SymmetryController* m_symmetry = nullptr;
    BrushDock* m_brushDock = nullptr;
    PropertiesDock* m_propertiesDock = nullptr;
    QWidget* m_symmetryPanel = nullptr;          // the Mirror section, until Properties takes it
    QAction* m_showStencilAction = nullptr;      // §8 Q
    QAction* m_transformStencilAction = nullptr; // §8 S
    QAction* m_setUpChannelAction = nullptr;
    LayerController* m_layerController = nullptr;
    FreezeController* m_freeze = nullptr;
    LayersDock* m_layersDock = nullptr;
    AlphaShelf* m_stamps = nullptr;
    AlphaShelf* m_stencils = nullptr;
    StencilController* m_stencil = nullptr;
    BrushPresets* m_brushPresets = nullptr;
    StampDock* m_stampDock = nullptr;
    StencilDock* m_stencilDock = nullptr;
    PresetDock* m_presetDock = nullptr;
    QAction* m_favouriteAction = nullptr;   // library.toggleFavourite (library_view.h), Edit menu
    QAction* m_quickPopupAction = nullptr;  // brush.quickPopup
    QAction* m_findCommandAction = nullptr; // help.findCommand
    QPointer<QuickPopup> m_quickPopup;
    QPointer<CommandSearch> m_commandSearch;
    LightingController* m_lighting = nullptr;
    MaterialController* m_materials = nullptr;
    MaterialDock* m_materialDock = nullptr;
    LightsDock* m_lightsDock = nullptr;
    PaintController* m_paint = nullptr;
    PaintToolsDock* m_paintToolsDock = nullptr;
    PaintLayersDock* m_paintLayersDock = nullptr;
    bool m_wasLit = false; // the shading before the lighting's last change
    ProjectController* m_project = nullptr;
    ExtractMapsController* m_extractMaps = nullptr;
    DisplacementImportController* m_displacementImport = nullptr;
    ExportController* m_export = nullptr;
    UvController* m_uv = nullptr;
    UvLayoutDock* m_uvLayoutDock = nullptr;
    RemeshController* m_remesh = nullptr;
    GuideController* m_guides = nullptr;
    AutosaveController* m_autosave = nullptr;
    RecoverySession* m_session = nullptr;
    QPointer<RecoveryDialog> m_recoveryDialog;
    QMenu* m_meshMenu = nullptr;
    QMenu* m_windowsMenu = nullptr;
    LayoutPresets* m_layoutPresets = nullptr;
    QAction* m_litAction = nullptr;
    ViewModesController* m_viewModes = nullptr;
    ViewportFiltersDock* m_viewportFiltersDock = nullptr;
    QAction* m_importAction = nullptr;
    QAction* m_undoAction = nullptr;
    QAction* m_redoAction = nullptr;
    QAction* m_redoAlternativeAction = nullptr;
    QLabel* m_levelIndicator = nullptr;
    ToolSummary* m_toolSummary = nullptr;
    std::vector<QAction*> m_levelActions; // disabled while a level is built or uploaded
    platform::TabletApi m_tabletApiInUse = platform::TabletApi::SystemDefault;
    std::vector<input::NavigationScheme> m_schemes;
    NavigationPreferences m_navigation;
    QAction* m_wireframeAction = nullptr;
    QAction* m_gridAction = nullptr;
    QAction* m_groundPlaneAction = nullptr;
    QAction* m_orthographicAction = nullptr;
    QAction* m_nextTrayAction = nullptr; // §8 Tab, the viewport's (main_window_paint.cpp)
    QString m_lastImportDirectory;
    TutorialController* m_tutorial = nullptr;
    HelpBrowser* m_helpBrowser = nullptr;
};

} // namespace cumadh::app
