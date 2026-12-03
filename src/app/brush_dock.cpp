#include "app/brush_dock.h"

#include "app/alpha_shelf.h"
#include "app/tool_tile.h"
#include "app/tray_layout.h"
#include "app/widget_keys.h"

#include <QAction>
#include <QDir>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

// The brush tiles: all 18 in one row in a wide tool tray under the viewport (layout_presets.h);
// as it narrows, the tray balances them over more rows, nine to a row at half a screen at 150 %
// (tray_layout.h; QA 2026-10, half-screen windows), down to three.
constexpr int kMostButtonColumns = 18;
constexpr int kFewestButtonColumns = 3;
constexpr int kPreferredButtonColumns = 9; // what the tray asks the window for

} // namespace

BrushDock::BrushDock(const std::array<QAction*, sculpt::kBrushKindCount>& brushActions, QWidget* parent)
    : QDockWidget(tr("Sculpt Tools"), parent) {
    setObjectName(QStringLiteral("dock.sculptTools"));
    auto* panel = new QWidget(this);
    auto* brushes = new QWidget(panel);

    // The brushes in §3's order, row by row (Tab follows the same order).
    auto* buttons = m_tiles =
        new TrayLayout(brushes, kFewestButtonColumns, kMostButtonColumns, kPreferredButtonColumns);
    const QDir thumbnails(QDir(defaultAssetsDirectory()).filePath(QStringLiteral("brush_thumbnails/sculpt")));
    for (std::size_t k = 0; k < brushActions.size(); ++k) {
        const auto id = QString::fromLatin1(sculpt::brushId(static_cast<sculpt::BrushKind>(k)));
        buttons->addWidget(
            new ToolTile(brushActions[k], thumbnails.filePath(id + QStringLiteral(".png")), brushes));
    }

    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->addWidget(brushes);
    panelLayout->addStretch();
    setWidget(panel);
    buttons->followDock(this); // its least height counts only while it is in front
    keepKeysForWidgets(brushes);
}

} // namespace cumadh::app
