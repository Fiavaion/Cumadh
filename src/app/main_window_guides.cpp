// MainWindow's guide curve commands: Mesh > Guide Curves (Cumadh extension, PRD M5; ADR-026;
// guide_controller.h). Each is a QAction with a stable id registered with the hotkey system,
// so every shortcut is remappable (none has a default: Mudbox has no such commands).

#include "app/guide_controller.h"
#include "app/hotkeys.h"
#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/stroke_controller.h"

#include <QAction>
#include <QMenu>
#include <QSignalBlocker>
#include <QStatusBar>

namespace cumadh::app {

void MainWindow::createGuideCommands(QMenu* meshMenu) {
    m_guides = new GuideController(m_viewport, m_levels, m_symmetry, this);
    m_strokes->setGuides(m_guides);
    connect(m_guides, &GuideController::message, this,
            [this](const QString& text) { statusBar()->showMessage(text, 10'000); });

    QMenu* menu = meshMenu->addMenu(tr("&Guide Curves (Beta)"));
    QAction* draw =
        addCommand(menu, QStringLiteral("guides.draw"), tr("&Draw Guide Curves"), QString(),
                   tr("Early beta: draw curves on the model that the remesher's edge loops follow; hold Ctrl "
                      "to erase curves"));
    draw->setCheckable(true);
    QAction* clear = addCommand(menu, QStringLiteral("guides.clear"), tr("&Clear Guide Curves"), QString(),
                                tr("Remove every guide curve of the current model"));
    QAction* show = addCommand(menu, QStringLiteral("guides.show"), tr("&Show Guide Curves"), QString(),
                               tr("Show the guide curves over the model"));
    show->setCheckable(true);
    show->setChecked(m_guides->showGuides());

    connect(draw, &QAction::toggled, m_guides, &GuideController::setDrawMode);
    connect(m_guides, &GuideController::drawModeChanged, this, [this, draw](bool on) {
        const QSignalBlocker blocker(draw);
        draw->setChecked(on);
        if (on) {
            m_paint->setPaintMode(false); // one mode at a time: drawing curves is not painting
        }
    });
    connect(m_paint, &PaintController::modeChanged, m_guides, [this](bool painting) {
        if (painting) {
            m_guides->setDrawMode(false);
        }
    });
    connect(clear, &QAction::triggered, m_guides, [this] { m_guides->clear(); });
    connect(show, &QAction::toggled, m_guides, &GuideController::setShowGuides);
}

} // namespace cumadh::app
