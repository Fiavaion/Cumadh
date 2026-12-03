// The main window's view modes (MUDBOX_PARITY §1 "Viewport Filters" window, §10 "Viewport
// display and filters"; ADR-035): View > Shading (Matcap, Lit, Flat), View > Matcap (the
// library), View > Viewport Filters (Ambient Occlusion, Cavity) and the Viewport Filters panel.
// Every command is remappable (hotkeys.h); the panel's place among the docks is arrangeDocks'.

#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/view_modes_controller.h"
#include "app/viewport_filters_dock.h"
#include "render/matcap.h"

#include <QAction>
#include <QActionGroup>
#include <QMenu>
#include <QSignalBlocker>

#include <vector>

namespace cumadh::app {

void MainWindow::createViewModeMenus(QMenu* viewMenu) {
    m_viewModes = new ViewModesController(m_viewport, m_lighting, this);

    // §10 shading modes, one at a time. §8 lists no keys for them; L ("lit") is free in the
    // default table, Matcap and Flat have none (every key is remappable). Lit Shading keeps
    // toggling with L: the group allows none checked, which means Matcap.
    QMenu* shadingMenu = viewMenu->addMenu(tr("&Shading"));
    QAction* matcap = addCommand(shadingMenu, QStringLiteral("view.shadingMatcap"), tr("&Matcap Shading"),
                                 QString(), tr("Shade with the chosen matcap, for sculpting"));
    m_litAction = addCommand(shadingMenu, QStringLiteral("view.litShading"), tr("L&it Shading (PBR)"),
                             QStringLiteral("L"),
                             tr("Shade with materials, lights and the environment instead of the matcap"));
    QAction* flat =
        addCommand(shadingMenu, QStringLiteral("view.shadingFlat"), tr("&Flat Shading"), QString(),
                   tr("Show every polygon as a flat facet, to see the mesh's density"));
    auto* shadingGroup = new QActionGroup(this);
    shadingGroup->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    for (QAction* action : {matcap, m_litAction, flat}) {
        action->setCheckable(true);
        shadingGroup->addAction(action);
    }
    const auto syncShading = [this, matcap, flat] {
        const render::ShadingMode shading = m_lighting->shading();
        for (auto [action, mode] :
             {std::pair{matcap, render::ShadingMode::Matcap},
              std::pair{m_litAction, render::ShadingMode::Lit}, std::pair{flat, render::ShadingMode::Flat}}) {
            const QSignalBlocker blocker(action);
            action->setChecked(shading == mode);
        }
    };
    const auto choose = [this, syncShading](render::ShadingMode mode) {
        m_lighting->setShading(mode);
        syncShading(); // also when nothing changed: a second trigger unchecked the action
    };
    connect(matcap, &QAction::triggered, this, [choose] { choose(render::ShadingMode::Matcap); });
    connect(m_litAction, &QAction::triggered, this,
            [choose](bool on) { choose(on ? render::ShadingMode::Lit : render::ShadingMode::Matcap); });
    connect(flat, &QAction::triggered, this,
            [choose](bool on) { choose(on ? render::ShadingMode::Flat : render::ShadingMode::Matcap); });
    connect(m_lighting, &LightingController::changed, this, syncShading);
    syncShading();

    // §10 "Matcap (with library)".
    QMenu* matcapMenu = viewMenu->addMenu(tr("Mat&cap"));
    auto* matcapGroup = new QActionGroup(this);
    std::vector<QAction*> matcapActions;
    for (std::size_t i = 0; i < render::kMatcapStyles.size(); ++i) {
        const render::MatcapStyle style = render::kMatcapStyles[i];
        QString id = QString::fromLatin1(render::matcapId(style));
        id[0] = id[0].toUpper();
        QAction* action = addCommand(matcapMenu, QStringLiteral("view.matcap%1").arg(id),
                                     matcapDisplayName(static_cast<int>(i)), QString(),
                                     tr("Use this matcap for Matcap shading"));
        action->setCheckable(true);
        matcapGroup->addAction(action);
        connect(action, &QAction::triggered, m_viewModes, [this, style] { m_viewModes->setMatcap(style); });
        matcapActions.push_back(action);
    }

    // §10 viewport filters, off by default.
    QMenu* filtersMenu = viewMenu->addMenu(tr("Viewport Fi&lters"));
    QAction* ambientOcclusion =
        addCommand(filtersMenu, QStringLiteral("view.ambientOcclusion"), tr("&Ambient Occlusion"), QString(),
                   tr("Darken creases and hollows that light reaches less"));
    QAction* cavity = addCommand(filtersMenu, QStringLiteral("view.cavity"), tr("&Cavity"), QString(),
                                 tr("Darken crevices and lighten ridges, to bring out fine detail"));
    ambientOcclusion->setCheckable(true);
    cavity->setCheckable(true);
    connect(ambientOcclusion, &QAction::triggered, m_viewModes, &ViewModesController::setAmbientOcclusion);
    connect(cavity, &QAction::triggered, m_viewModes, &ViewModesController::setCavity);

    const auto syncViewModes = [this, matcapActions, ambientOcclusion, cavity] {
        for (std::size_t i = 0; i < matcapActions.size(); ++i) {
            const QSignalBlocker blocker(matcapActions[i]);
            matcapActions[i]->setChecked(render::kMatcapStyles[i] == m_viewModes->matcap());
        }
        const QSignalBlocker aoBlocker(ambientOcclusion);
        ambientOcclusion->setChecked(m_viewModes->filters().ambientOcclusion);
        const QSignalBlocker cavityBlocker(cavity);
        cavity->setChecked(m_viewModes->filters().cavity);
    };
    connect(m_viewModes, &ViewModesController::changed, this, syncViewModes);
    syncViewModes();

    // MUDBOX_PARITY §1 Viewport Filters window: closed until opened from the Windows menu.
    ViewportFiltersDock::Actions actions;
    actions.matcap = matcap;
    actions.lit = m_litAction;
    actions.flat = flat;
    actions.wireframe = m_wireframeAction;
    actions.ambientOcclusion = ambientOcclusion;
    actions.cavity = cavity;
    m_viewportFiltersDock = new ViewportFiltersDock(m_viewModes, m_lighting, actions, this);
    addDockWidget(Qt::RightDockWidgetArea, m_viewportFiltersDock);
}

} // namespace cumadh::app
