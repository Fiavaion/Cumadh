#include "app/main_window.h"

#include "app/autosave_controller.h"
#include "app/brush_dock.h"
#include "app/camera_dock.h"
#include "app/displacement_import_controller.h"
#include "app/export_controller.h"
#include "app/extract_maps_controller.h"
#include "app/freeze_controller.h"
#include "app/hotkeys.h"
#include "app/import_options_dialog.h"
#include "app/layer_controller.h"
#include "app/layers_dock.h"
#include "app/layout_presets.h"
#include "app/level_controller.h"
#include "app/objects_dock.h"
#include "app/preferences/preferences_dialog.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "app/remesh_controller.h"
#include "app/status_bar.h"
#include "app/stroke_controller.h"
#include "app/symmetry_controller.h"
#include "app/symmetry_panel.h"
#include "app/tablet_dock.h"
#include "app/uv_controller.h"
#include "app/viewport/pointer_input.h"
#include "app/viewport/viewport_navigator.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/widget_keys.h"
#include "core/mesh/triangulate.h"
#include "core/scene/navigation.h"
#include "core/scene/scene.h"
#include "io/import.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QStringList>
#include <QVulkanInstance>
#include <QWidget>
#include <QWindow>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>

namespace cumadh::app {

MainWindow::MainWindow(QVulkanInstance* vulkan)
    : m_viewport(new VulkanViewport), m_hotkeys(new HotkeyManager(this)) {
    setWindowTitle(QStringLiteral("Cumadh"));
    resize(1280, 800);

    m_viewport->setVulkanInstance(vulkan);
    // The container takes ownership of the viewport window and sizes it with the layout.
    QWidget* container = QWidget::createWindowContainer(m_viewport, this);
    container->setAccessibleName(tr("3D viewport"));
    container->setAccessibleDescription(
        tr("Ctrl+Tab moves the keyboard focus to the panels, Shift+Tab back; Tab brings the next tool tray "
           "to the front"));
    container->setFocusPolicy(Qt::StrongFocus);
    // The viewport never vanishes in a narrow window (main_window_layout.cpp; QA 2026-10: at
    // 1000 px wide it did).
    container->setMinimumWidth(kViewportFloor);
    setCentralWidget(container);
    // Tab bars above their panels, before any dock is added (owner hand test 2026-12-03: with
    // Qt's default, South, clicking "Sculpt Tools" changed the panel above the click). The
    // right column keeps its full height beside the bottom tool tray (layout_presets.h).
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    setStatusBar(new StatusBar(this)); // long messages elided, not cut off under the level
    deselectSpinBoxesOnFocusOut(qApp); // no stale selection after a click in the viewport
    connect(m_viewport, &VulkanViewport::renderError, this, &MainWindow::showRenderError);
    connect(m_viewport, &VulkanViewport::cameraChanged, this, &MainWindow::syncProjectionAction);
    m_navigator = new ViewportNavigator(m_viewport);
    m_viewport->installEventFilter(this); // Tab out of the viewport (eventFilter)
    container->installEventFilter(this);  // and of its container, when the key lands there
    // Installed last, so its filter runs first and sees the input navigation consumes.
    m_pointerInput = new PointerInputRecorder(m_viewport);

    m_objectsDock = new ObjectsDock(m_viewport, this);
    addDockWidget(Qt::RightDockWidgetArea, m_objectsDock);
    m_cameraDock = new CameraDock(m_viewport, this);
    addDockWidget(Qt::RightDockWidgetArea, m_cameraDock);
    m_tabletDock = new TabletDock(m_pointerInput, this);
    addDockWidget(Qt::RightDockWidgetArea, m_tabletDock);
    m_tabletDock->hide(); // a diagnostic: shown from the Windows menu or its hotkey
    setTabletApiInUse(m_tabletApiInUse);

    // MUDBOX_PARITY §1 heads-up level and §7 levels: the current object's level, in the
    // status bar and (keyboard-readable) in the Objects panel.
    m_levels = new LevelController(m_viewport, m_objectsDock, this);
    m_levelIndicator = new QLabel(this);
    m_levelIndicator->setObjectName(QStringLiteral("status.level"));
    m_levelIndicator->setAccessibleName(tr("Subdivision level"));
    statusBar()->addPermanentWidget(m_levelIndicator);
    connect(m_levels, &LevelController::levelsChanged, this, &MainWindow::updateLevelIndicator);
    connect(m_levels, &LevelController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });
    connect(m_viewport, &VulkanViewport::sceneChanged, this, &MainWindow::updateLevelIndicator);
    connect(m_viewport, &VulkanViewport::objectLevelChanged, this, &MainWindow::updateLevelIndicator);
    connect(m_objectsDock, &ObjectsDock::currentObjectChanged, this, &MainWindow::updateLevelIndicator);

    // Sculpting (ARCHITECTURE §3): strokes run on the stroke worker; their undo records
    // join the level commands' history.
    m_strokes = new StrokeController(m_viewport, m_navigator, m_pointerInput, m_levels, this);
    connect(m_strokes, &StrokeController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });
    // MUDBOX_PARITY §3 Mirror: the symmetry each stroke takes.
    m_symmetry = new SymmetryController(m_viewport, m_levels, this);
    m_strokes->setSymmetry(m_symmetry);
    connect(m_symmetry, &SymmetryController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });

    createMenus();
    createHelpMenu(); // after the controllers the tutorial watches; before arrangeDocks tracks the panels
    arrangeDocks();
    updateLevelIndicator();
    createToolSummary();

    QString error;
    if (m_hotkeys->load(&error)) {
        statusBar()->showMessage(tr("Ready"));
    } else {
        statusBar()->showMessage(tr("Saved hotkeys could not be read (%1); using the defaults.").arg(error));
    }
    m_schemes = availableSchemes(nullptr); // problems with user scheme files are logged
    applyNavigationPreferences(loadNavigationPreferences());
}

MainWindow::~MainWindow() {
    stopBackgroundWork();
    // The viewport (the scene's owner) goes first, before the controllers that report on
    // it, as it did when it was simply the first child: with tabbed docks Qt no longer
    // destroys the children in creation order (cumadh --smoke-quit-mid-stroke saw the
    // controllers go first).
    delete centralWidget();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    // Unsaved changes: Save (then close once saved), Don't Save, or Cancel (ADR-020).
    if (m_project != nullptr && !m_project->maybeSave([this] { close(); })) {
        event->ignore();
        return;
    }
    stopBackgroundWork();          // closing during a long level build waits for it
    m_layoutPresets->saveOnQuit(); // the panels as the user left them, next launch (normal runs)
    QMainWindow::closeEvent(event);
}

void MainWindow::stopBackgroundWork() {
    // Strokes first: their undo records go to the level controller's history.
    m_strokes->shutDown();
    m_levels->shutDown();
    if (m_uv != nullptr) {
        m_uv->shutDown(); // an unwrap reads only its own copy of the mesh
    }
    if (m_autosave != nullptr) {
        m_autosave->shutDown(); // its write reads only its own copy of the scene
    }
    if (m_project != nullptr) {
        m_project->shutDown();
        m_extractMaps->shutDown();
        m_export->shutDown();
        m_remesh->shutDown();
    }
    if (m_displacementImport != nullptr) {
        m_displacementImport->shutDown(); // with the other jobs, not left to aboutToQuit (TD-060)
    }
}

QString MainWindow::sceneChangeRefused() const {
    if (m_levels->busy()) {
        return tr("Cumadh is still working on the last command (a subdivision level, undo or redo).");
    }
    if (m_strokes->strokeInProgress()) {
        return tr("A stroke is still being applied.");
    }
    if (m_project != nullptr && (m_project->busy() || m_extractMaps->busy() || m_export->busy())) {
        return tr("A project, export or map extraction job is still running.");
    }
    if (m_uv != nullptr && m_uv->busy()) {
        return tr("Auto UV is still running.");
    }
    if (m_remesh != nullptr && m_remesh->busy()) {
        return tr("A remesh is still running.");
    }
    // Its job reads the mesh and then adds a layer: no autosave copy or new scene meanwhile.
    if (m_displacementImport != nullptr && m_displacementImport->busy()) {
        return tr("A displacement map is still being imported.");
    }
    return {};
}

void MainWindow::updateSceneActions() { m_importAction->setEnabled(sceneChangeRefused().isEmpty()); }

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    // The viewport is a native child window, so Qt's Tab focus chain stops at it:
    // without this, keyboard users could not Tab from the viewport to the panels
    // (.claude/rules/accessibility.md, no keyboard traps). Tab itself is the viewport's
    // MUDBOX_PARITY §8 Next Tool Tray while that command has it (main_window_paint.cpp), so
    // Ctrl+Tab moves the focus on from here (as from any control that takes Tab) and
    // Shift+Tab (Ctrl+Shift+Tab too) back.
    if ((watched == m_viewport || watched == centralWidget()) && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const bool tab = key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab;
        const Qt::KeyboardModifiers modifiers =
            key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
        if (tab && (modifiers == Qt::NoModifier || modifiers == Qt::ControlModifier)) {
            const bool backward = key->key() == Qt::Key_Backtab;
            const bool trayKey = !backward && modifiers == Qt::NoModifier && m_nextTrayAction != nullptr &&
                                 m_nextTrayAction->shortcut() == QKeySequence(Qt::Key_Tab);
            if (trayKey) {
                // The key reached the viewport window rather than the shortcut on its container.
                m_nextTrayAction->trigger();
            } else {
                focusNextWidgetFromViewport(backward);
            }
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::focusNextWidgetFromViewport(bool backward) {
    QWidget* container = centralWidget();
    QWidget* next = container;
    do {
        next = backward ? next->previousInFocusChain() : next->nextInFocusChain();
    } while (next != container &&
             !(next->isVisible() && next->isEnabled() && (next->focusPolicy() & Qt::TabFocus)));
    windowHandle()->requestActivate(); // take keyboard focus back from the viewport window
    next->setFocus(backward ? Qt::BacktabFocusReason : Qt::TabFocusReason);
}

void MainWindow::applyNavigationPreferences(const NavigationPreferences& preferences) {
    m_navigation = preferences;
    // §2 / PRD D8: an unknown scheme id falls back to Maya.
    m_navigator->controller().setScheme(schemeById(m_schemes, preferences.schemeId));
    m_navigator->controller().settings().wheelTowardCursor = preferences.wheelTowardCursor;
    m_navigator->setTumbleOnObject(preferences.tumbleOnObject);
}

QAction* MainWindow::addCommand(QMenu* menu, const QString& id, const QString& text,
                                const QString& defaultShortcut, const QString& statusTip) {
    QAction* action = menu->addAction(text);
    action->setObjectName(id);
    action->setStatusTip(statusTip);
    m_hotkeys->registerAction(action, defaultShortcut);
    return action;
}

void MainWindow::createMenus() {
    // Default shortcuts are Qt portable text and are not translated: they are the
    // hotkey system's defaults (MUDBOX_PARITY §8), remapped in Preferences.
    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
    m_importAction = addCommand(fileMenu, QStringLiteral("file.import"), tr("&Import…"),
                                QStringLiteral("Ctrl+I"), tr("Open a mesh file and show it in the viewport"));
    connect(m_importAction, &QAction::triggered, this, &MainWindow::importMeshWithDialog);
    // A new scene waits for the jobs that write the current one (sceneChangeRefused).
    connect(m_levels, &LevelController::busyChanged, this, &MainWindow::updateSceneActions);
    connect(m_strokes, &StrokeController::strokeStateChanged, this, &MainWindow::updateSceneActions);
    updateSceneActions();
    fileMenu->addSeparator();
    QAction* quitAction =
        addCommand(fileMenu, QStringLiteral("file.quit"), tr("&Quit"),
                   QKeySequence(QKeySequence::Quit).toString(QKeySequence::PortableText), tr("Close Cumadh"));
    connect(quitAction, &QAction::triggered, this, &QWidget::close);

    QMenu* editMenu = menuBar()->addMenu(tr("&Edit"));
    // MUDBOX_PARITY §8 Ctrl+Z / Ctrl+Y; Ctrl+Shift+Z is the other common redo key, a
    // separate remappable command so both work.
    m_undoAction = addCommand(editMenu, QStringLiteral("edit.undo"), tr("&Undo"), QStringLiteral("Ctrl+Z"),
                              tr("Undo the last stroke or level command"));
    m_redoAction = addCommand(editMenu, QStringLiteral("edit.redo"), tr("&Redo"), QStringLiteral("Ctrl+Y"),
                              tr("Redo what was last undone"));
    m_redoAlternativeAction = new QAction(tr("Redo (Alternative Key)"), this);
    m_redoAlternativeAction->setObjectName(QStringLiteral("edit.redoAlternative"));
    m_redoAlternativeAction->setStatusTip(m_redoAction->statusTip());
    addAction(m_redoAlternativeAction); // not in the menu; its shortcut works in the window
    m_hotkeys->registerAction(m_redoAlternativeAction, QStringLiteral("Ctrl+Shift+Z"));
    connect(m_undoAction, &QAction::triggered, m_levels, &LevelController::undo);
    connect(m_redoAction, &QAction::triggered, m_levels, &LevelController::redo);
    connect(m_redoAlternativeAction, &QAction::triggered, m_levels, &LevelController::redo);
    connect(m_levels, &LevelController::historyChanged, this, &MainWindow::updateHistoryActions);
    connect(m_levels, &LevelController::busyChanged, this, &MainWindow::updateHistoryActions);
    connect(m_strokes, &StrokeController::strokeStateChanged, this, &MainWindow::updateHistoryActions);
    updateHistoryActions();
    QAction* beforePreferences = editMenu->addSeparator();
    QAction* preferencesAction = addCommand(editMenu, QStringLiteral("edit.preferences"), tr("&Preferences…"),
                                            QStringLiteral("Ctrl+,"), tr("Change navigation and hotkeys"));
    preferencesAction->setMenuRole(QAction::PreferencesRole);
    connect(preferencesAction, &QAction::triggered, this, &MainWindow::showPreferences);

    createMeshMenu();
    createSculptMenu();
    // The libraries' Add to or Remove from Favourites (createAlphaPanels), between the history and
    // Preferences: enabled while a stamp, stencil or preset library has the keyboard focus.
    editMenu->insertAction(beforePreferences, m_favouriteAction);
    editMenu->insertSeparator(m_favouriteAction);
    createViewMenu();
    createProjectCommands(fileMenu);
}

void MainWindow::updateHistoryActions() {
    m_undoAction->setEnabled(m_levels->canUndo());
    m_redoAction->setEnabled(m_levels->canRedo());
    m_redoAlternativeAction->setEnabled(m_redoAction->isEnabled());
    m_undoAction->setText(m_levels->undoText());
    m_redoAction->setText(m_levels->redoText());
}

void MainWindow::createSculptMenu() {
    // MUDBOX_PARITY §3 brushes, in §3's order, and §8 B / M brush adjustments. The brush
    // commands have no default keys (§8 lists none, Mudbox has none); they are in the
    // hotkey table to be bound. Mnemonics are unique within the menu.
    QMenu* sculptMenu = menuBar()->addMenu(tr("S&culpt"));
    auto* brushes = new QActionGroup(this);
    std::array<QAction*, sculpt::kBrushKindCount> brushActions{};
    // Freeze has no mnemonic: every letter of it is taken in this menu (LESSON-UI-008).
    const QString menuText[sculpt::kBrushKindCount] = {
        tr("&Sculpt"), tr("S&mooth"), tr("&Grab"),    tr("&Pinch"),   tr("&Flatten"),  tr("F&oamy"),
        tr("Spra&y"),  tr("&Repeat"), tr("&Imprint"), tr("&Wax"),     tr("S&crape"),   tr("Fi&ll"),
        tr("&Knife"),  tr("Sm&ear"),  tr("&Bulge"),   tr("&Amplify"), tr("Co&ntrast"), tr("Freeze")};
    const QString tips[sculpt::kBrushKindCount] = {
        tr("Raise the surface along its normal; hold Ctrl to dig in"),
        tr("Relax the surface toward its neighbours (also Shift with any brush)"),
        tr("Grab the surface under the cursor and move it with the cursor"),
        tr("Pull the surface toward the stroke's centre line; hold Ctrl to push it away"),
        tr("Flatten the surface onto the plane under the stroke's start; hold Ctrl to push away from it"),
        tr("Build up soft, rounded volume along the surface normals; hold Ctrl to deflate"),
        tr("Scatter small dabs at random within the brush; hold Ctrl to dig in"),
        tr("Press the brush's impression again and again along the stroke; hold Ctrl to press in"),
        tr("Press one impression where you click; hold Ctrl to press in"),
        tr("Build up clay-like layers that level off softly; hold Ctrl to carve"),
        tr("Scrape high points down to the surface under the brush; hold Ctrl to fill"),
        tr("Fill low points up to the surface under the brush; hold Ctrl to scrape"),
        tr("Cut a sharp crease along the stroke; hold Ctrl to raise a sharp ridge"),
        tr("Grab the surface under the cursor and slide it along itself"),
        tr("Inflate the surface along each point's normal; hold Ctrl to deflate"),
        tr("Exaggerate fine detail; hold Ctrl to soften it"),
        tr("Push high areas higher and low areas lower; hold Ctrl to even them out"),
        tr("Paint frozen areas, which no brush moves; hold Ctrl to unfreeze, Shift to smooth the edge, "
           "Ctrl+Shift to invert")};
    for (std::size_t k = 0; k < sculpt::kBrushKindCount; ++k) {
        const auto kind = static_cast<sculpt::BrushKind>(k);
        QAction* action =
            addCommand(sculptMenu, QStringLiteral("brush.") + QString::fromLatin1(sculpt::brushId(kind)),
                       menuText[k], QString(), tips[k]);
        action->setCheckable(true);
        action->setChecked(kind == m_strokes->brush());
        brushes->addAction(action);
        connect(action, &QAction::triggered, m_strokes, [this, kind] { m_strokes->setBrush(kind); });
        brushActions[k] = action;
    }
    connect(m_strokes, &StrokeController::brushChanged, this, [brushActions](sculpt::BrushKind kind) {
        brushActions[static_cast<std::size_t>(kind)]->setChecked(true);
    });
    sculptMenu->addSeparator();
    QAction* adjustSize = addCommand(sculptMenu, QStringLiteral("brush.adjustSize"), tr("Adjust Brush Si&ze"),
                                     QStringLiteral("B"), tr("Then drag left or right in the viewport"));
    QAction* adjustStrength =
        addCommand(sculptMenu, QStringLiteral("brush.adjustStrength"), tr("Adjust Brush S&trength"),
                   QStringLiteral("M"), tr("Then drag left or right in the viewport"));
    adjustSize->setAutoRepeat(false);
    adjustStrength->setAutoRepeat(false);
    connect(adjustSize, &QAction::triggered, m_strokes, &StrokeController::armSizeAdjust);
    connect(adjustStrength, &QAction::triggered, m_strokes, &StrokeController::armStrengthAdjust);
    createQuickPopupCommand(sculptMenu); // the brush's essentials at the pointer (Shift+Space)

    m_brushDock = new BrushDock(brushActions, this);
    addDockWidget(Qt::BottomDockWidgetArea, m_brushDock); // the tool tray, MUDBOX_PARITY §1
    // The Mirror submenu now, in its place in the Sculpt menu; the controls go to the Properties
    // panel (createPropertiesPanel).
    m_symmetryPanel = new SymmetryPanel(m_symmetry, sculptMenu, m_hotkeys, this);
    m_symmetryPanel->hide();
    createAlphaPanels(sculptMenu); // MUDBOX_PARITY §5 stamps and stencils, PRD M3 brush presets
}

void MainWindow::createMeshMenu() {
    // MUDBOX_PARITY §11 Mesh menu (add and delete levels) with the §8 default hotkeys:
    // Shift+D adds a level, Page Up/Page Down step between levels.
    QMenu* meshMenu = menuBar()->addMenu(tr("&Mesh"));
    m_meshMenu = meshMenu;
    struct Command {
        const char* id;
        QString text;
        const char* shortcut;
        QString statusTip;
        void (LevelController::*run)();
    };
    const Command commands[] = {
        {"mesh.addLevel", tr("&Add New Subdivision Level"), "Shift+D",
         tr("Subdivide the current object once more and show the new level"), &LevelController::addLevel},
        {"mesh.stepUp", tr("Step &Up a Level"), "PgUp", tr("Show the current object's next higher level"),
         &LevelController::stepUp},
        {"mesh.stepDown", tr("Step &Down a Level"), "PgDown",
         tr("Show the current object's next lower level"), &LevelController::stepDown},
    };
    for (const Command& command : commands) {
        QAction* action = addCommand(meshMenu, QString::fromLatin1(command.id), command.text,
                                     QString::fromLatin1(command.shortcut), command.statusTip);
        connect(action, &QAction::triggered, m_levels, command.run);
        m_levelActions.push_back(action);
    }
    meshMenu->addSeparator();
    QAction* deleteHighest =
        addCommand(meshMenu, QStringLiteral("mesh.deleteHighestLevel"), tr("Delete &Highest Level"),
                   QString(), tr("Delete the current object's highest subdivision level"));
    connect(deleteHighest, &QAction::triggered, m_levels, [this] { m_levels->deleteHighestLevel(); });
    QAction* deleteLower =
        addCommand(meshMenu, QStringLiteral("mesh.deleteLowerLevels"), tr("Delete &Lower Levels"), QString(),
                   tr("Make the shown level the current object's base and delete the levels below it"));
    connect(deleteLower, &QAction::triggered, m_levels, [this] { m_levels->deleteLowerLevels(); });
    m_levelActions.push_back(deleteHighest);
    m_levelActions.push_back(deleteLower);

    // MUDBOX_PARITY §7 sculpt layers: the Mesh menu's submenu and the Layers panel share
    // the commands; strokes write the current layer.
    meshMenu->addSeparator();
    QMenu* layersMenu = meshMenu->addMenu(tr("Sculpt La&yers"));
    m_layerController = new LayerController(m_viewport, m_levels, this);
    m_strokes->setLayers(m_layerController);
    connect(m_objectsDock, &ObjectsDock::currentObjectChanged, m_layerController,
            &LayerController::layersChanged);
    connect(m_layerController, &LayerController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });
    m_layersDock = new LayersDock(m_layerController, m_levels, layersMenu, m_hotkeys, this);

    // MUDBOX_PARITY §7 freeze: invert, clear, by curvature, border, and the overlay.
    m_freeze = new FreezeController(m_viewport, m_levels, meshMenu, m_hotkeys, this, this);
    connect(m_freeze, &FreezeController::displayChanged, this, &MainWindow::refreshFreezeDisplay);
    // The stripes are 12 logical pixels apart: set from the start (the renderer's default is
    // 12 framebuffer pixels, wrong at any other scale; M3 bug, M4 review B3) and again whenever
    // the viewport's scale changes (another monitor, another scale setting).
    refreshFreezeDisplay();
    connect(m_viewport, &VulkanViewport::scaleChanged, this, &MainWindow::refreshFreezeDisplay);
    connect(m_freeze, &FreezeController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });
    addDockWidget(Qt::RightDockWidgetArea, m_layersDock);

    connect(m_levels, &LevelController::busyChanged, this, [this](bool busy) {
        for (QAction* action : m_levelActions) {
            action->setEnabled(!busy);
        }
    });
}

void MainWindow::updateLevelIndicator() {
    const QString text = m_levels->indicatorText();
    m_levelIndicator->setText(text);
    m_objectsDock->setLevelText(text);
}

void MainWindow::createViewMenu() {
    QMenu* viewMenu = menuBar()->addMenu(tr("&View"));

    // §2 framing: F frames the selection, A frames everything.
    QAction* frameSelected = addCommand(viewMenu, QStringLiteral("view.frameSelected"), tr("&Frame Selected"),
                                        QStringLiteral("F"), tr("Fit the selected object in the view"));
    QAction* frameAll = addCommand(viewMenu, QStringLiteral("view.frameAll"), tr("Frame &All"),
                                   QStringLiteral("A"), tr("Fit everything in the view"));
    connect(frameSelected, &QAction::triggered, m_viewport, &VulkanViewport::frameSelection);
    connect(frameAll, &QAction::triggered, m_viewport, &VulkanViewport::frameAll);
    viewMenu->addSeparator();

    // Display toggles (MUDBOX_PARITY §10). Wireframe's default hotkey W is from §8.
    const render::DisplayOptions defaults = m_viewport->displayOptions();
    const auto addToggle = [this, viewMenu](const QString& id, const QString& text, const QString& shortcut,
                                            const QString& statusTip, bool checked) {
        QAction* action = addCommand(viewMenu, id, text, shortcut, statusTip);
        action->setCheckable(true);
        action->setChecked(checked);
        connect(action, &QAction::toggled, this, &MainWindow::syncDisplayOptions);
        return action;
    };
    m_wireframeAction = addToggle(QStringLiteral("view.wireframe"), tr("&Wireframe"), QStringLiteral("W"),
                                  tr("Show the mesh's polygon edges"), defaults.wireframe);
    m_gridAction = addToggle(QStringLiteral("view.grid"), tr("&Grid"), QStringLiteral("G"),
                             tr("Show grid lines on the ground"), defaults.grid);
    m_groundPlaneAction = addToggle(QStringLiteral("view.groundPlane"), tr("Ground &Plane"), QString(),
                                    tr("Show the ground plane"), defaults.groundPlane);
    createMaterialPanels(viewMenu); // §10 Lit Shading, and the Material and Lights panels
    createPaintPanels(viewMenu);    // §7 paint layers, §9 painting (before the panel commands)
    createUvPanels();               // PRD M5 Auto UV and the UV Layout panel (after paint)
    createPropertiesPanel();        // MUDBOX_PARITY §1 Properties (after the paint panels)
    viewMenu->addSeparator();

    createCameraMenus(viewMenu);

    // MUDBOX_PARITY §1 menus "... Windows, Help": every panel, then Layout (arrangeDocks). View
    // keeps the view toggles.
    m_windowsMenu = menuBar()->addMenu(tr("&Windows"));
    addPanelCommands(m_windowsMenu);
}

void MainWindow::setTabletApiInUse(platform::TabletApi api) {
    m_tabletApiInUse = api;
    QString description;
    if (!platform::tabletApiSelectable()) {
        description = tr("System tablet support");
    } else if (api == platform::TabletApi::Wintab) {
        description = tr("Wintab");
    } else {
        description = tr("Windows Ink");
    }
    m_tabletDock->setTabletApi(description);
}

void MainWindow::createCameraMenus(QMenu* viewMenu) {
    // §2 / §8: Space toggles perspective and orthographic.
    m_orthographicAction =
        addCommand(viewMenu, QStringLiteral("view.orthographic"), tr("&Orthographic"),
                   QStringLiteral("Space"), tr("Switch between perspective and orthographic projection"));
    m_orthographicAction->setCheckable(true);
    // The check mark follows the camera (syncProjectionAction), so a trigger toggles.
    connect(m_orthographicAction, &QAction::triggered, this, [this] {
        togglePerspective(m_viewport->camera());
        m_viewport->notifyCameraChanged();
    });

    // §2 orthographic presets, on the numeric keypad by default (Ctrl for the opposite
    // side), as the parity spec's "numpad / View menu" asks.
    QMenu* views = viewMenu->addMenu(tr("Orthographic &Views"));
    struct Preset {
        const char* id;
        QString text;
        const char* shortcut;
        ViewAxis axis;
    };
    const Preset presets[] = {
        {"view.front", tr("&Front"), "Num+1", ViewAxis::Front},
        {"view.back", tr("&Back"), "Ctrl+Num+1", ViewAxis::Back},
        {"view.right", tr("&Right"), "Num+3", ViewAxis::Right},
        {"view.left", tr("&Left"), "Ctrl+Num+3", ViewAxis::Left},
        {"view.top", tr("&Top"), "Num+7", ViewAxis::Top},
        {"view.bottom", tr("Botto&m"), "Ctrl+Num+7", ViewAxis::Bottom},
    };
    for (const Preset& preset : presets) {
        QAction* action =
            addCommand(views, QString::fromLatin1(preset.id), preset.text,
                       QString::fromLatin1(preset.shortcut), tr("Look at the model from this side"));
        connect(action, &QAction::triggered, this, [this, axis = preset.axis] { setOrthographicView(axis); });
    }

    // §2 / §8 camera bookmarks: Ctrl+1..9 store, 1..9 recall.
    QMenu* bookmarks = viewMenu->addMenu(tr("Camera &Bookmarks"));
    for (int slot = 1; slot <= CameraBookmarks::kCount; ++slot) {
        QAction* recall = addCommand(bookmarks, QStringLiteral("camera.recallBookmark%1").arg(slot),
                                     tr("Recall Bookmark &%1").arg(slot), QString::number(slot),
                                     tr("Return to the view saved in bookmark %1").arg(slot));
        connect(recall, &QAction::triggered, this, [this, slot] {
            if (!m_viewport->recallBookmark(slot)) {
                statusBar()->showMessage(tr("Camera bookmark %1 is empty").arg(slot), 4000);
            }
        });
    }
    bookmarks->addSeparator();
    for (int slot = 1; slot <= CameraBookmarks::kCount; ++slot) {
        QAction* store = addCommand(bookmarks, QStringLiteral("camera.storeBookmark%1").arg(slot),
                                    tr("Store Bookmark %1").arg(slot), QStringLiteral("Ctrl+%1").arg(slot),
                                    tr("Save the current view in bookmark %1").arg(slot));
        connect(store, &QAction::triggered, this, [this, slot] {
            m_viewport->storeBookmark(slot);
            statusBar()->showMessage(tr("Stored camera bookmark %1").arg(slot), 3000);
        });
    }
}

void MainWindow::setOrthographicView(ViewAxis axis) {
    cumadh::setOrthographicView(m_viewport->camera(), axis); // §2 orthographic presets
    m_viewport->notifyCameraChanged();
}

void MainWindow::syncProjectionAction() {
    const QSignalBlocker blocker(m_orthographicAction);
    m_orthographicAction->setChecked(m_viewport->camera().projection == ProjectionMode::Orthographic);
}

void MainWindow::syncDisplayOptions() {
    render::DisplayOptions options = m_viewport->displayOptions(); // the shading and lights stay
    options.wireframe = m_wireframeAction->isChecked();
    options.grid = m_gridAction->isChecked();
    options.groundPlane = m_groundPlaneAction->isChecked();
    applyFreezeDisplay(options);
    m_viewport->setDisplayOptions(options);
}

void MainWindow::refreshFreezeDisplay() {
    render::DisplayOptions options = m_viewport->displayOptions(); // only the overlay changes
    applyFreezeDisplay(options);
    m_viewport->setDisplayOptions(options);
}

void MainWindow::applyFreezeDisplay(render::DisplayOptions& options) const {
    options.showFreeze = m_freeze->showFreeze();
    options.freezeOpacity = static_cast<float>(m_freeze->overlayOpacityPercent()) / 100.0f;
    // Stripes 12 logical pixels apart, whatever the display's scale.
    options.freezeStripePixels = static_cast<float>(12.0 * m_viewport->devicePixelRatio());
}

void MainWindow::showPreferences() {
    const platform::TabletApi savedTabletApi = loadTabletApi();
    PreferencesDialog dialog(m_hotkeys->map(), m_hotkeys->actions(), m_navigation, m_schemes, savedTabletApi,
                             loadAutosavePreferences(), loadDisplayPreferences(), this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    bool saved = applyAutosavePreferences(dialog.autosave());
    saved = saveDisplayPreferences(dialog.display()) && saved;
    applyDisplayPreferences(dialog.display());
    if (dialog.tabletApi() != savedTabletApi) {
        saved = saveTabletApi(dialog.tabletApi()) && saved;
        setTabletApiInUse(platform::setTabletApi(dialog.tabletApi()));
        if (dialog.tabletApi() == platform::TabletApi::Wintab &&
            m_tabletApiInUse != platform::TabletApi::Wintab) {
            QMessageBox::warning(
                this, tr("Preferences"),
                tr("Wintab could not be started, so Cumadh keeps using Windows Ink. Wintab needs "
                   "the tablet maker's driver (wintab32.dll)."));
        }
    }
    m_hotkeys->setMap(dialog.hotkeys());
    QString error;
    if (!m_hotkeys->save(&error)) {
        QMessageBox::warning(this, tr("Preferences"), tr("The hotkeys could not be saved: %1").arg(error));
    }
    applyNavigationPreferences(dialog.navigation());
    saved = saveNavigationPreferences(m_navigation) && saved;
    if (!saved) { // audit 2026-11-25 M8: a failed write was only logged
        QMessageBox::warning(this, tr("Preferences"),
                             tr("The preferences could not be saved to disk. They apply until Cumadh "
                                "closes, and the earlier ones return the next time it starts."));
    }
}

void MainWindow::importMeshWithDialog() {
    // Import replaces the scene: unsaved changes are offered a save first (ADR-020).
    if (m_project != nullptr && !m_project->maybeSave([this] { importMeshWithDialog(); })) {
        return;
    }
    // "All supported meshes (*.obj *.ply)" followed by one entry per format.
    QStringList allPatterns;
    QStringList filters;
    for (const io::ImportFormat& format : io::importFormats()) {
        const QString pattern = QStringLiteral("*") + QString::fromUtf8(format.extension);
        allPatterns << pattern;
        filters << QStringLiteral("%1 (%2)").arg(QString::fromUtf8(format.name), pattern);
    }
    filters.prepend(tr("All supported meshes (%1)").arg(allPatterns.join(QLatin1Char(' '))));

    const QString path = QFileDialog::getOpenFileName(this, tr("Import Mesh"), m_lastImportDirectory,
                                                      filters.join(QStringLiteral(";;")));
    if (path.isEmpty()) {
        return;
    }
    m_lastImportDirectory = QFileInfo(path).absolutePath();
    // MUDBOX_PARITY §12 import options, for formats that can hold several objects. The
    // choice is remembered and offered again next time.
    const io::ImportFormat* format = io::findImportFormat(toPath(path));
    if (format != nullptr && format->severalObjects) {
        ImportOptionsDialog options(QFileInfo(path).fileName(), loadCombineImportedObjects(), this);
        if (options.exec() != QDialog::Accepted) {
            return;
        }
        saveCombineImportedObjects(options.combineObjects());
    }
    QString error;
    if (!importMeshFile(path, &error)) {
        QMessageBox::warning(this, tr("Import Mesh"), error);
    }
}

bool MainWindow::importMeshFile(const QString& path, QString* error) {
    const QString fileName = QFileInfo(path).fileName();
    if (const QString busy = sceneChangeRefused(); !busy.isEmpty()) {
        //: %1 file name, %2 why (a sentence)
        const QString message =
            tr("%1 was not imported: %2 Import it again when that has finished.").arg(fileName, busy);
        statusBar()->showMessage(message, 10'000);
        if (error != nullptr) {
            *error = message;
        }
        return false;
    }
    if (!QFileInfo(path).isFile()) { // QA 2026-10: a file named on the command line that is gone
        //: %1 the file's full path
        const QString message = tr("Cumadh cannot find the file %1.").arg(QDir::toNativeSeparators(path));
        statusBar()->showMessage(message, 10'000);
        if (error != nullptr) {
            *error = message;
        }
        return false;
    }
    statusBar()->showMessage(tr("Importing %1…").arg(fileName));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QElapsedTimer timer;
    timer.start();

    io::ImportOptions options;
    options.combineObjects = loadCombineImportedObjects();
    io::SceneReadResult result = io::importScene(toPath(path), options);
    const double readSeconds = static_cast<double>(timer.elapsed()) / 1000.0;
    bool ok = result.ok();
    QString message;
    if (!ok) {
        message = tr("Could not import %1: %2").arg(fileName, QString::fromStdString(result.error));
    } else {
        auto scene = std::make_shared<Scene>(std::move(result.scene));
        const std::size_t objects = scene->objects.size();
        uint64_t triangles = 0;
        uint64_t vertices = 0;
        for (const SceneObject& object : scene->objects) {
            triangles += triangleCount(object.mesh.active());
            vertices += object.mesh.active().vertexCount();
        }
        ok = m_viewport->setScene(std::move(scene), &message); // reports running out of memory
        const double totalSeconds = static_cast<double>(timer.elapsed()) / 1000.0;
        spdlog::info("Imported {}: {} objects, {} vertices, {} triangles; read in {:.2f} s, displayed after "
                     "{:.2f} s",
                     fileName.toStdString(), objects, vertices, triangles, readSeconds, totalSeconds);
        // Counts with their plural forms ("1 triangle", "3,072 triangles"); %Ln takes an int.
        const auto count = [](uint64_t n) {
            return static_cast<int>(std::min<uint64_t>(n, std::numeric_limits<int>::max()));
        };
        const QString vertexText = tr("%Ln vertices", nullptr, count(vertices));
        const QString triangleText = tr("%Ln triangles", nullptr, count(triangles));
        if (ok && objects == 1) {
            //: %1 file name, %2 "1,538 vertices", %3 "3,072 triangles", %4 seconds
            message = tr("%1: %2, %3, imported in %4 s")
                          .arg(fileName, vertexText, triangleText, QLocale().toString(totalSeconds, 'f', 1));
        } else if (ok) {
            //: %1 file name, %2 "3 objects", %3 "1,538 vertices", %4 "3,072 triangles", %5 seconds
            message = tr("%1: %2, %3, %4, imported in %5 s")
                          .arg(fileName, tr("%Ln objects", nullptr, count(objects)), vertexText, triangleText,
                               QLocale().toString(totalSeconds, 'f', 1));
        }
    }

    QApplication::restoreOverrideCursor();
    statusBar()->showMessage(message);
    if (ok) { // a refused import leaves the scene, and so the title, as it was
        setWindowTitle(tr("%1 - Cumadh").arg(fileName));
    }
    if (!ok && error != nullptr) {
        *error = message;
    }
    return ok;
}

void MainWindow::showRenderError(const QString& message) {
    statusBar()->showMessage(message);
    // Window-modal but not blocking: the event loop (and `cumadh --smoke`) keeps running.
    auto* box = new QMessageBox(QMessageBox::Critical, tr("Viewport"), message, QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

} // namespace cumadh::app
