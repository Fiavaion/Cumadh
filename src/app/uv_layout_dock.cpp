#include "app/uv_layout_dock.h"

#include "app/level_controller.h"
#include "app/uv_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/widget_keys.h"
#include "core/image/udim.h"
#include "core/mesh/adjacency.h"
#include "core/scene/scene.h"
#include "uv/uv_metrics.h"

#include <QEvent>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <set>

namespace cumadh::app {
namespace {

// Counting charts needs the mesh's adjacency; past this many faces the panel skips it.
constexpr std::size_t kMaxFacesForCharts = 500'000;
constexpr int kRetryMs = 200;
constexpr qint64 kMaxTilesDrawn = 400; // 10 UDIM columns by 40 rows

} // namespace

UvLayoutView::UvLayoutView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("uvLayout.view"));
    setAccessibleName(tr("UV layout"));
    setMinimumSize(160, 160);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void UvLayoutView::setLayout(std::vector<QLineF> edges, QRect tiles) {
    m_edges = std::move(edges);
    m_tiles = tiles.isValid() ? tiles : QRect(0, 0, 1, 1);
    m_stale = true;
    update();
}

QImage UvLayoutView::picture() {
    if (m_stale) {
        redraw();
    }
    return m_cache;
}

void UvLayoutView::paintEvent(QPaintEvent*) {
    if (m_stale) {
        redraw();
    }
    QPainter painter(this);
    painter.drawImage(0, 0, m_cache);
}

void UvLayoutView::resizeEvent(QResizeEvent* event) {
    m_stale = true;
    QWidget::resizeEvent(event);
}

void UvLayoutView::changeEvent(QEvent* event) {
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::DevicePixelRatioChange) {
        m_stale = true;
        update();
    }
    QWidget::changeEvent(event);
}

void UvLayoutView::redraw() {
    m_stale = false;
    const qreal ratio = devicePixelRatioF();
    m_cache = QImage((QSizeF(size()) * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
    m_cache.setDevicePixelRatio(ratio);
    const QPalette& colours = palette();
    m_cache.fill(colours.color(QPalette::Base));
    QPainter painter(&m_cache);
    const qreal margin = 8.0;
    const int columns = std::max(1, m_tiles.width());
    const int rows = std::max(1, m_tiles.height());
    const qreal side =
        std::max(1.0, std::min((width() - 2 * margin) / columns, (height() - 2 * margin) / rows));
    const QPointF origin(margin + (width() - 2 * margin - side * columns) / 2.0,
                         margin + (height() - 2 * margin - side * rows) / 2.0);
    // UV v points up, the image's y down.
    const auto toWidget = [&](QPointF uv) {
        return QPointF(origin.x() + (uv.x() - m_tiles.x()) * side,
                       origin.y() + (m_tiles.y() + rows - uv.y()) * side);
    };

    // The tiles: dashed borders and their numbers (core/image/udim.h).
    QPen border(colours.color(QPalette::WindowText));
    border.setStyle(Qt::DashLine);
    border.setCosmetic(true);
    painter.setPen(border);
    // Tile borders only for a layout of a sensible size: UVs in pixel units span millions
    // of "tiles", and one rectangle each froze the window (audit 2026-11-25 M3).
    const bool drawTiles = qint64{rows} * columns <= kMaxTilesDrawn;
    if (!drawTiles) {
        painter.drawRect(QRectF(toWidget(QPointF(m_tiles.x(), m_tiles.y() + rows)),
                                toWidget(QPointF(m_tiles.x() + columns, m_tiles.y()))));
    }
    for (int row = 0; drawTiles && row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            const int u = m_tiles.x() + column;
            const int v = m_tiles.y() + row;
            const QRectF tile(toWidget(QPointF(u, v + 1)), toWidget(QPointF(u + 1, v)));
            painter.drawRect(tile);
            if (const std::optional<int> number = udimTile(u, v)) {
                painter.drawText(tile.adjusted(4, 2, -4, -2), Qt::AlignTop | Qt::AlignLeft,
                                 QString::number(*number));
            }
        }
    }

    if (m_edges.empty()) {
        painter.drawText(QRectF(rect()), Qt::AlignCenter, tr("No UVs"));
        return;
    }
    QPen line(colours.color(QPalette::Text));
    line.setCosmetic(true);
    line.setWidthF(1.0);
    painter.setPen(line);
    painter.setRenderHint(QPainter::Antialiasing, m_edges.size() < 200'000);
    std::vector<QLineF> mapped;
    mapped.reserve(m_edges.size());
    for (const QLineF& edge : m_edges) {
        mapped.emplace_back(toWidget(edge.p1()), toWidget(edge.p2()));
    }
    painter.drawLines(mapped.data(), static_cast<int>(mapped.size()));
}

UvLayoutDock::UvLayoutDock(VulkanViewport* viewport, LevelController* levels, UvController* uv,
                           QWidget* parent)
    : QDockWidget(tr("UV Layout"), parent), m_viewport(viewport), m_levels(levels), m_uv(uv) {
    setObjectName(QStringLiteral("dock.uvLayout"));
    auto* contents = new QWidget(this);
    m_summary = new QLabel(contents);
    m_summary->setObjectName(QStringLiteral("uvLayout.summary"));
    m_summary->setAccessibleName(tr("UV layout"));
    m_summary->setWordWrap(true);
    makeKeyboardReadable(m_summary);
    m_view = new UvLayoutView(contents);
    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_summary);
    layout->addWidget(m_view, 1);
    setWidget(contents);

    m_retry.setSingleShot(true);
    m_retry.setInterval(kRetryMs);
    connect(&m_retry, &QTimer::timeout, this, &UvLayoutDock::refresh);
    connect(m_viewport, &VulkanViewport::sceneChanged, this, &UvLayoutDock::refresh);
    connect(m_levels, &LevelController::historyChanged, this, &UvLayoutDock::refresh);
    connect(m_uv, &UvController::uvsChanged, this, &UvLayoutDock::refresh);
    refresh();
}

QString UvLayoutDock::summary() const { return m_summary->text(); }

void UvLayoutDock::showEvent(QShowEvent* event) {
    QDockWidget::showEvent(event);
    refresh();
}

void UvLayoutDock::refresh() {
    if (!isVisible()) {
        return; // read again when shown
    }
    if (m_levels->busy()) {
        m_retry.start(); // a job may be writing the UVs
        return;
    }
    const std::optional<std::size_t> object = m_levels->targetObject();
    const Scene* scene = m_viewport->scene();
    if (!object || scene == nullptr || *object >= scene->objects.size()) {
        m_summary->setText(tr("There is no object."));
        m_view->setAccessibleDescription(m_summary->text());
        m_view->setLayout({}, QRect(0, 0, 1, 1));
        return;
    }
    const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
    if (!lock.owns_lock()) {
        m_retry.start();
        return;
    }
    const SceneObject& target = scene->objects[*object];
    const QString name = QString::fromStdString(target.name);
    const Mesh& base = target.mesh.base();
    if (base.uvs.empty() || base.uvs.size() != base.corners.size()) {
        m_summary->setText(tr("%1 has no UVs. Mesh > UV > Auto UV makes them.").arg(name));
        m_view->setAccessibleDescription(m_summary->text());
        m_view->setLayout({}, QRect(0, 0, 1, 1));
        return;
    }
    // A whole tile index from a UV coordinate. UVs come from files unchecked: one that is
    // not a number counts as 0, and pixel-unit UVs (0 to 4096) stay within int's range.
    const auto tileIndex = [](float coordinate, bool up) {
        if (!std::isfinite(coordinate)) {
            return 0;
        }
        const float bounded = std::clamp(coordinate, -1.0e6f, 1.0e6f);
        return static_cast<int>(up ? std::ceil(bounded) : std::floor(bounded));
    };
    std::vector<QLineF> edges;
    edges.reserve(base.corners.size());
    float minU = base.uvs.front().x, maxU = minU, minV = base.uvs.front().y, maxV = minV;
    std::set<int> tiles;
    for (const Face& face : base.faces) {
        for (uint32_t c = 0; c < face.cornerCount; ++c) {
            const Vec2 a = base.uvs[face.firstCorner + c];
            const Vec2 b = base.uvs[face.firstCorner + (c + 1) % face.cornerCount];
            edges.emplace_back(a.x, a.y, b.x, b.y);
            minU = std::min(minU, a.x);
            maxU = std::max(maxU, a.x);
            minV = std::min(minV, a.y);
            maxV = std::max(maxV, a.y);
        }
        if (face.cornerCount > 0) {
            const Vec2 first = base.uvs[face.firstCorner];
            if (const std::optional<int> tile =
                    udimTile(tileIndex(first.x, false), tileIndex(first.y, false))) {
                tiles.insert(*tile);
            }
        }
    }
    const int u0 = tileIndex(minU, false);
    const int v0 = tileIndex(minV, false);
    const int columns = std::max(1, tileIndex(maxU, true) - u0);
    const int rows = std::max(1, tileIndex(maxV, true) - v0);
    QStringList tileNames;
    for (const int tile : tiles) {
        if (tileNames.size() == 8) {
            tileNames << QStringLiteral("…");
            break;
        }
        tileNames << QString::number(tile);
    }
    QString text;
    if (base.faceCount() <= kMaxFacesForCharts) {
        uint32_t charts = 0;
        uv::uvCharts(base, buildAdjacency(base), &charts);
        //: %1 object, %2 "12 UV charts" (islands), %3 UDIM tile numbers, %n how many tiles
        text = tr("%1: %2 on tile(s) %3.", nullptr, static_cast<int>(tiles.size()))
                   .arg(name)
                   .arg(tr("%Ln UV charts", nullptr, static_cast<int>(charts)))
                   .arg(tileNames.join(QStringLiteral(", ")));
    } else {
        //: %1 object, %2 UDIM tile numbers, %n how many tiles
        text = tr("%1: UVs on tile(s) %2.", nullptr, static_cast<int>(tiles.size()))
                   .arg(name, tileNames.join(QStringLiteral(", ")));
    }
    if (const std::optional<uv::UnwrapResult>& last = m_uv->lastResult()) {
        text +=
            QLatin1Char(' ') + tr("Last Auto UV took %1 s.").arg(QLocale().toString(last->seconds, 'f', 1));
    }
    m_summary->setText(text);
    m_view->setAccessibleDescription(text);
    m_view->setLayout(std::move(edges), QRect(u0, v0, columns, rows));
}

} // namespace cumadh::app
