#include "app/paint_tools_dock.h"

#include "app/alpha_shelf.h"
#include "app/tool_tile.h"
#include "app/tray_layout.h"
#include "app/widget_keys.h"

#include "paint/paint_settings.h"

#include <QAction>
#include <QDir>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

// Seven tiles (Paint Mode and the six brushes): one row when wide, balanced over rows as the tray
// narrows, three to a row at the fewest (tray_layout.h).
constexpr int kMostButtonColumns = 7;
constexpr int kFewestButtonColumns = 3;
constexpr int kPreferredButtonColumns = 4; // what the tray asks the window for

} // namespace

PaintToolsDock::PaintToolsDock(const std::array<QAction*, 6>& brushActions, QAction* paintMode,
                               QWidget* parent)
    : QDockWidget(tr("Paint Tools"), parent) {
    setObjectName(QStringLiteral("dock.paintTools"));
    auto* panel = new QWidget(this);
    auto* brushes = new QWidget(panel);

    // Paint Mode (a command, so a text-only tile), then the brushes (§9's order of the six).
    auto* buttons = m_tiles =
        new TrayLayout(brushes, kFewestButtonColumns, kMostButtonColumns, kPreferredButtonColumns);
    buttons->addWidget(new ToolTile(paintMode, QString(), brushes));
    const QDir thumbnails(QDir(defaultAssetsDirectory()).filePath(QStringLiteral("brush_thumbnails/paint")));
    for (std::size_t k = 0; k < brushActions.size(); ++k) {
        const auto id = QString::fromLatin1(paint::paintBrushId(static_cast<paint::PaintBrushKind>(k)));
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
