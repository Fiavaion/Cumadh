// The main window's texture painting (PRD M4; MUDBOX_PARITY §1 "Paint Tools" tray, §7
// paint layers, §9 painting; ADR-019): the Paint menu (Paint Mode, the six paint brushes,
// Set Up Channel and the paint layer commands), the Paint Tools and Paint Layers panels,
// and what turns on with paint mode. Their place among the docks is arrangeDocks'
// (main_window_alphas.cpp).

#include "app/brush_dock.h"
#include "app/channel_setup_dialog.h"
#include "app/dock_panels.h"
#include "app/help/tutorial_controller.h"
#include "app/help/tutorial_dock.h"
#include "app/hotkeys.h"
#include "app/layout_presets.h"
#include "app/lighting_controller.h"
#include "app/lights_dock.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/material_dock.h"
#include "app/paint_controller.h"
#include "app/paint_layers_dock.h"
#include "app/paint_tools_dock.h"
#include "app/stroke_controller.h"

#include <QAction>
#include <QActionGroup>
#include <QDockWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QStatusBar>

#include <array>

namespace cumadh::app {

void MainWindow::createPaintPanels(QMenu* viewMenu) {
    m_paint = new PaintController(m_viewport, m_levels, m_materials, this);
    m_paint->setStencilSource(m_stencil, m_stencils);
    m_paint->setWorkerRunner([this](std::function<void()> job) { m_strokes->runOnWorker(std::move(job)); });
    m_strokes->setPaint(m_paint);
    connect(m_paint, &PaintController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });

    // No mnemonic: every letter of "Paint" is taken at the window's level (Preset, Far clip,
    // Field of view, Near clip, Tangent; LESSON-UI-008). Alt or F10 and the arrows reach it.
    auto* paintMenu = new QMenu(tr("Paint"), this);
    menuBar()->insertMenu(viewMenu->menuAction(), paintMenu);
    // Paint mode: strokes paint instead of sculpting. MUDBOX_PARITY §8 lists no key for it
    // (its Tab cycles the tool trays, below); P is free in the default table and remappable
    // like every hotkey.
    QAction* paintMode =
        addCommand(paintMenu, QStringLiteral("paint.mode"), tr("Paint &Mode"), QStringLiteral("P"),
                   tr("Paint the current channel instead of sculpting (choose a sculpt brush to "
                      "sculpt again)"));
    paintMode->setCheckable(true);
    connect(paintMode, &QAction::toggled, m_paint, &PaintController::setPaintMode);
    connect(m_paint, &PaintController::modeChanged, paintMode, [paintMode](bool on) {
        const QSignalBlocker blocker(paintMode);
        paintMode->setChecked(on);
    });
    paintMenu->addSeparator();

    // §9 tools, each with no default key (Mudbox has none), in the hotkey table to bind.
    auto* brushes = new QActionGroup(this);
    std::array<QAction*, kPaintBrushCount> brushActions{};
    const QString menuText[kPaintBrushCount] = {tr("Paint &Brush"), tr("&Airbrush"),   tr("&Dry Brush"),
                                                tr("&Clone"),       tr("Pr&ojection"), tr("Paint &Erase")};
    const QString tips[kPaintBrushCount] = {
        tr("Paint the colour, up to the brush's strength in one stroke"),
        tr("Spray the colour, building up where dabs overlap"),
        tr("Paint only the raised parts of the surface under the brush"),
        tr("Copy paint from the set UV offset"),
        tr("Paint the stencil's image onto the surface where the stencil lies"),
        tr("Remove paint from the current layer")};
    for (std::size_t k = 0; k < kPaintBrushCount; ++k) {
        const auto kind = static_cast<paint::PaintBrushKind>(k);
        QAction* action = addCommand(
            paintMenu, QStringLiteral("paintBrush.") + QString::fromLatin1(paint::paintBrushId(kind)),
            menuText[k], QString(), tips[k]);
        action->setCheckable(true);
        action->setChecked(kind == m_paint->brush());
        brushes->addAction(action);
        connect(action, &QAction::triggered, m_paint, [this, kind] { m_paint->setBrush(kind); });
        brushActions[k] = action;
    }
    connect(m_paint, &PaintController::brushChanged, this, [brushActions](paint::PaintBrushKind kind) {
        brushActions[static_cast<std::size_t>(kind)]->setChecked(true);
    });
    paintMenu->addSeparator();
    QAction* setUp =
        addCommand(paintMenu, QStringLiteral("paint.setUpChannel"), tr("&Set Up Channel…"), QString(),
                   tr("Give the current object's channel its textures: size, format, UDIM tiles"));
    connect(setUp, &QAction::triggered, this, [this] {
        const std::vector<int> udims = m_paint->targetUdims();
        if (m_paint->objectName().isEmpty() || udims.empty()) {
            QMessageBox::information(this, tr("Set Up Channel"),
                                     m_paint->objectName().isEmpty()
                                         ? tr("There is no object to paint.")
                                         : tr("This object has no UVs, so it cannot be painted. Run "
                                              "Mesh > UV > Auto UV first."));
            return;
        }
        ChannelSetupDialog dialog(m_paint->channel(), m_paint->objectName(), udims, this);
        if (dialog.exec() != QDialog::Accepted) {
            return;
        }
        QString error;
        if (!m_paint->setupChannel(dialog.side(), dialog.format(), &error)) {
            QMessageBox::warning(this, tr("Set Up Channel"), error);
        }
    });
    paintMenu->addSeparator();

    m_paintToolsDock = new PaintToolsDock(m_paint, m_strokes, brushActions, paintMode, setUp, this);
    m_paintLayersDock = new PaintLayersDock(m_paint, m_levels, paintMenu, m_hotkeys, setUp, this);
    addDockWidget(Qt::BottomDockWidgetArea, m_paintToolsDock); // the tool tray, MUDBOX_PARITY §1
    addDockWidget(Qt::RightDockWidgetArea, m_paintLayersDock);

    // MUDBOX_PARITY §8 "Tab: cycle sculpt/paint tool trays": the next tray (Sculpt Tools,
    // Paint Tools, which share the tool tray, layout_presets.h) to the front; the keyboard focus stays
    // where it is, so sculpting goes on. The key belongs to the viewport alone (a widget
    // shortcut on it, and eventFilter for keys the viewport window receives): in panels and
    // dialogs Tab keeps moving the keyboard focus, and from the viewport Ctrl+Tab and Shift+Tab
    // do (.claude/rules/accessibility.md, no keyboard traps).
    m_nextTrayAction = addCommand(viewMenu, QStringLiteral("view.nextToolTray"), tr("Next Tool Tra&y"),
                                  QStringLiteral("Tab"),
                                  tr("Bring the next tool tray (Sculpt Tools, Paint Tools) to the front"));
    m_nextTrayAction->setShortcutContext(Qt::WidgetShortcut);
    centralWidget()->addAction(m_nextTrayAction);
    connect(m_nextTrayAction, &QAction::triggered, this, [this] {
        const std::array<QDockWidget*, 2> trays = {m_brushDock, m_paintToolsDock};
        std::size_t next = 0; // the first tray when none is on screen
        for (std::size_t i = 0; i < trays.size(); ++i) {
            if (panelOnScreen(trays[i])) {
                next = (i + 1) % trays.size();
            }
        }
        trays[next]->show();
        trays[next]->raise();
        //: %1 a panel's title, such as "Paint Tools"
        statusBar()->showMessage(tr("Tool tray: %1").arg(trays[next]->windowTitle()), 5'000);
    });

    // Painting shows only in lit shading, with the material and lights at hand: paint mode
    // turns Lit Shading on, and Lit Shading (by either way) opens the Material and Lights
    // panels in their place, in front, without taking the keyboard focus.
    // A running tutorial's panel stays in front, though it shares their place (QA 2026-10:
    // P at step 7, "Paint a colour", hid the step behind the Material panel).
    const auto openMaterialPanels = [this] {
        for (QDockWidget* dock :
             {static_cast<QDockWidget*>(m_lightsDock), static_cast<QDockWidget*>(m_materialDock)}) {
            dock->show();
            dock->raise();
        }
        if (m_tutorial != nullptr && m_tutorial->active() && m_tutorial->dock()->isVisible()) {
            m_tutorial->dock()->raise();
        }
    };
    // MUDBOX_PARITY §1 layout presets: entering paint mode arranges the Painting layout (Paint
    // Tools and Paint Layers in front, Material open in the tray) and leaving it Sculpting, unless
    // the user chose Custom (layout_presets.h). After the material panels open, so the paint
    // panels are the ones in front.
    connect(m_paint, &PaintController::modeChanged, this, [this, openMaterialPanels](bool on) {
        if (on) {
            m_lighting->setShading(render::ShadingMode::Lit);
            openMaterialPanels();
        }
        if (m_layoutPresets != nullptr) {
            m_layoutPresets->followMode(on);
        }
    });
    m_wasLit = m_lighting->shading() == render::ShadingMode::Lit;
    connect(m_lighting, &LightingController::changed, this, [this, openMaterialPanels] {
        const bool lit = m_lighting->shading() == render::ShadingMode::Lit;
        if (lit && !m_wasLit) {
            openMaterialPanels();
        }
        m_wasLit = lit;
    });
}

} // namespace cumadh::app
