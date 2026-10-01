// The main window's stamps, stencils and brush presets (MUDBOX_PARITY §5, §8 Q and S;
// PRD M3 "stamp library panel", "stencil library panel", "Brush presets"), and the dock
// arrangement (main_window.h).

#include "app/alpha_shelf.h"
#include "app/brush_presets.h"
#include "app/camera_dock.h"
#include "app/hotkeys.h"
#include "app/layers_dock.h"
#include "app/main_window.h"
#include "app/objects_dock.h"
#include "app/preset_dock.h"
#include "app/stamp_dock.h"
#include "app/stencil_controller.h"
#include "app/stencil_dock.h"
#include "app/stroke_controller.h"

#include <QAction>
#include <QDir>
#include <QMenu>
#include <QStandardPaths>
#include <QStatusBar>

namespace cre::app {
namespace {

QString userFolder(const QString& name) {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)).filePath(name);
}

} // namespace

void MainWindow::createAlphaPanels(QMenu* sculptMenu) {
    const QDir assets(defaultAssetsDirectory());
    m_stamps = new AlphaShelf(sculpt::AlphaKind::Stamp, assets.filePath(QStringLiteral("stamps")),
                              userFolder(QStringLiteral("stamps")), this);
    m_stencils = new AlphaShelf(sculpt::AlphaKind::Stencil, assets.filePath(QStringLiteral("stencils")),
                                userFolder(QStringLiteral("stencils")), this);
    m_stencil = new StencilController(m_viewport, m_stencils, this);
    m_strokes->setAlphaSources(m_stamps, m_stencil);
    const auto showMessage = [this](const QString& text) { statusBar()->showMessage(text, 10'000); };
    connect(m_stencil, &StencilController::message, this, showMessage);

    // §8: Q shows or hides the stencil; S held with a drag moves, turns or scales it.
    sculptMenu->addSeparator();
    QMenu* stencilMenu = sculptMenu->addMenu(tr("Stencil"));
    QAction* show =
        addCommand(stencilMenu, QStringLiteral("stencil.show"), tr("Show Stencil"), QStringLiteral("Q"),
                   tr("Show or hide the stencil; a hidden stencil does not act"));
    show->setCheckable(true);
    show->setChecked(m_stencil->visible());
    connect(show, &QAction::toggled, m_stencil, &StencilController::setVisible);
    connect(m_stencil, &StencilController::changed, show,
            [this, show] { show->setChecked(m_stencil->visible()); });
    QAction* transform = addCommand(
        stencilMenu, QStringLiteral("stencil.transform"), tr("Transform Stencil"), QStringLiteral("S"),
        tr("Hold and drag in the viewport: left button moves the stencil, middle turns it, right scales "
           "it"));
    m_stencil->setTransformAction(transform);
    QAction* fit = addCommand(stencilMenu, QStringLiteral("stencil.fit"), tr("Fit Stencil to View"),
                              QString(), tr("Show the whole stencil, centred and unrotated"));
    connect(fit, &QAction::triggered, m_stencil, &StencilController::fitToView);

    m_brushPresets = new BrushPresets(BrushPresets::defaultFolder(), this);
    QString error;
    if (!m_brushPresets->load(&error)) {
        statusBar()->showMessage(tr("Your brush presets could not be read: %1").arg(error), 10'000);
    }

    m_stampDock = new StampDock(m_strokes, m_stamps, this);
    m_stencilDock = new StencilDock(m_stencil, m_stencils, show, transform, this);
    m_presetDock = new PresetDock(m_brushPresets, m_strokes, this);
    connect(m_presetDock, &PresetDock::message, this, showMessage);
    for (QDockWidget* dock :
         {static_cast<QDockWidget*>(m_stampDock), static_cast<QDockWidget*>(m_stencilDock),
          static_cast<QDockWidget*>(m_presetDock)}) {
        addDockWidget(Qt::LeftDockWidgetArea, dock);
    }
}

void MainWindow::addAlphaPanelToggles(QMenu* viewMenu) {
    struct Panel {
        QDockWidget* dock;
        const char* id;
        QString text;
        QString tip;
    };
    const Panel panels[] = {
        {m_stampDock, "window.stampsPanel", tr("Stamps Panel"),
         tr("Show or hide the stamp library and options")},
        {m_stencilDock, "window.stencilsPanel", tr("Stencils Panel"),
         tr("Show or hide the stencil library and options")},
        {m_presetDock, "window.brushPresetsPanel", tr("Brush Presets Panel"),
         tr("Show or hide the brush presets")},
    };
    for (const Panel& panel : panels) {
        QAction* action = panel.dock->toggleViewAction();
        action->setObjectName(QString::fromLatin1(panel.id));
        action->setText(panel.text);
        action->setStatusTip(panel.tip);
        viewMenu->addAction(action);
        m_hotkeys->registerAction(action, QString());
    }
}

void MainWindow::arrangeDocks() {
    // Right: Objects, Camera and Layers share one place (Layers in front, the panel used
    // most while sculpting), above Sculpt Tools and Falloff. Five panels stacked left
    // Layers about one row at 1366 x 768.
    tabifyDockWidget(m_objectsDock, m_layersDock);
    tabifyDockWidget(m_objectsDock, m_cameraDock);
    m_layersDock->raise();
    // Left: Stamps, Stencils and Brush Presets share the column's full height.
    tabifyDockWidget(m_stampDock, m_stencilDock);
    tabifyDockWidget(m_stampDock, m_presetDock);
    m_stampDock->raise();
}

} // namespace cre::app
