#include "app/paint_tools_dock.h"

#include "app/widget_keys.h"

#include <QAction>
#include <QGridLayout>
#include <QToolButton>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

// Two, so the tray (its names are long: "Paint Brush", "Projection") does not hold the
// panel wider than a half-screen window allows (QA 2026-10; main_window_layout.cpp).
constexpr std::size_t kButtonColumns = 2;

} // namespace

PaintToolsDock::PaintToolsDock(const std::array<QAction*, 6>& brushActions, QAction* paintMode,
                               QWidget* parent)
    : QDockWidget(tr("Paint Tools"), parent) {
    setObjectName(QStringLiteral("dock.paintTools"));
    auto* panel = new QWidget(this);
    auto* brushes = new QWidget(panel);

    // Paint Mode, then the brushes (§9's order of the six).
    auto* buttons = new QGridLayout(brushes);
    auto* mode = new QToolButton(brushes);
    mode->setDefaultAction(paintMode);
    mode->setToolButtonStyle(Qt::ToolButtonTextOnly);
    mode->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    mode->setFocusPolicy(Qt::StrongFocus);
    mode->setAccessibleName(paintMode->text().remove(QLatin1Char('&')));
    buttons->addWidget(mode, 0, 0, 1, static_cast<int>(kButtonColumns));
    for (std::size_t k = 0; k < brushActions.size(); ++k) {
        auto* button = new QToolButton(brushes);
        button->setDefaultAction(brushActions[k]);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setFocusPolicy(Qt::StrongFocus);
        button->setAccessibleName(brushActions[k]->text().remove(QLatin1Char('&')));
        buttons->addWidget(button, 1 + static_cast<int>(k / kButtonColumns),
                           static_cast<int>(k % kButtonColumns));
    }

    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->addWidget(brushes);
    panelLayout->addStretch();
    setWidget(panel);
    keepKeysForWidgets(brushes);
}

} // namespace cumadh::app
