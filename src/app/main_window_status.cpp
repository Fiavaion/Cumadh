// The status bar's tool line (docs/design/ui-overhaul.md option A, recommendation 5, "visibility of
// status"; slice S6): "Sculpt: Wax · Stamp: Noise · Stencil: none · Mirror: World X", left of the
// object text. It says what the next stroke will do, and follows every change to it: the brush, the
// stamp, the stencil, the mirror and the sculpt / paint mode.

#include "app/main_window.h"

#include "app/paint_controller.h"
#include "app/status_bar.h"
#include "app/stencil_controller.h"
#include "app/stroke_controller.h"
#include "app/symmetry_controller.h"

#include <QStatusBar>
#include <QStringList>

namespace cumadh::app {
namespace {

QString mirrorWords(SymmetryController::Choice choice) {
    switch (choice) {
    case SymmetryController::Choice::Off: return MainWindow::tr("off");
    case SymmetryController::Choice::WorldX: return MainWindow::tr("World X");
    case SymmetryController::Choice::WorldY: return MainWindow::tr("World Y");
    case SymmetryController::Choice::WorldZ: return MainWindow::tr("World Z");
    default: return SymmetryController::choiceName(choice); // Local X, Tangent, Topological, ...
    }
}

} // namespace

void MainWindow::createToolSummary() {
    m_toolSummary = new ToolSummary(this);
    // Before the level indicator, so the object text stays at the right-hand end.
    statusBar()->insertPermanentWidget(0, m_toolSummary);
    const auto update = [this] { updateToolSummary(); };
    connect(m_strokes, &StrokeController::brushChanged, this, update);
    connect(m_strokes, &StrokeController::settingsChanged, this, update); // the stamp is a brush setting
    connect(m_paint, &PaintController::modeChanged, this, update);
    connect(m_paint, &PaintController::brushChanged, this, update);
    connect(m_paint, &PaintController::settingsChanged, this, update);
    connect(m_symmetry, &SymmetryController::choiceChanged, this, update);
    connect(m_stencil, &StencilController::changed, this, update);
    updateToolSummary();
}

void MainWindow::updateToolSummary() {
    const bool painting = m_paint->paintMode();
    const QString mode = painting ? tr("Paint") : tr("Sculpt");
    const QString brush = painting ? paintBrushTitle(m_paint->brush()) : brushName(m_strokes->brush());
    // "Sculpt" for the Sculpt brush, "Sculpt: Wax" for the others.
    //: %1 sculpt or paint mode, %2 the brush's name, such as "Wax"
    const QString tool = brush == mode ? mode : tr("%1: %2").arg(mode, brush);

    const sculpt::StampOptions& stamp = m_strokes->activePreset().stamp;
    const QString stampName =
        stamp.enabled && !stamp.image.empty() ? QString::fromStdString(stamp.image) : tr("none");
    QString stencilName = tr("none");
    if (m_stencil->hasStencil()) {
        stencilName = m_stencil->visible() ? m_stencil->name()
                                           //: %1 the stencil's name; it is switched off
                                           : tr("%1 (hidden)").arg(m_stencil->name());
    }
    m_toolSummary->setParts({tool,
                             //: %1 the stamp's name, or "none"
                             tr("Stamp: %1").arg(stampName),
                             //: %1 the stencil's name, or "none"
                             tr("Stencil: %1").arg(stencilName),
                             //: %1 the mirror mode, such as "World X", or "off"
                             tr("Mirror: %1").arg(mirrorWords(m_symmetry->choice()))});
}

} // namespace cumadh::app
