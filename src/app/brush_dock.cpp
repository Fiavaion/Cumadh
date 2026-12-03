#include "app/brush_dock.h"

#include "app/tray_layout.h"
#include "app/widget_keys.h"

#include <QAction>
#include <QToolButton>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

// The brush buttons: 18 brushes in rows of up to nine (two rows in the full-width tool tray
// under the viewport, layout_presets.h); in a narrow window, rows of three (tray_layout.h; QA
// 2026-10, half-screen windows).
constexpr int kMostButtonColumns = 9;
constexpr int kFewestButtonColumns = 3;

} // namespace

BrushDock::BrushDock(const std::array<QAction*, sculpt::kBrushKindCount>& brushActions, QWidget* parent)
    : QDockWidget(tr("Sculpt Tools"), parent) {
    setObjectName(QStringLiteral("dock.sculptTools"));
    auto* panel = new QWidget(this);
    auto* brushes = new QWidget(panel);

    // The brushes in §3's order, row by row (Tab follows the same order).
    auto* buttons = new TrayLayout(brushes, kFewestButtonColumns, kMostButtonColumns);
    for (std::size_t k = 0; k < brushActions.size(); ++k) {
        QAction* action = brushActions[k];
        auto* button = new QToolButton(brushes);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setFocusPolicy(Qt::StrongFocus); // a Tab stop, pressed with Space
        button->setAccessibleName(action->text().remove(QLatin1Char('&')));
        buttons->addWidget(button);
    }

    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->addWidget(brushes);
    panelLayout->addStretch();
    setWidget(panel);
    keepKeysForWidgets(brushes);
}

} // namespace cumadh::app
