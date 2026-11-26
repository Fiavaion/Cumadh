#pragma once

// The UV Layout panel (PRD M5 "UV editor view (view-only in MVP)"; ADR-025): the current
// object's UVs drawn flat, over the grid of the UDIM tiles they use, each tile labelled
// with its number (core/image/udim.h). View only: nothing in it can be edited.
//
// It shows the base mesh's UVs (every level's are subdivided from them, ADR-025) as the
// edges of its faces, drawn with plain Qt painting into a cached image that is redrawn
// when the UVs, the object or the panel's size change. A line of text above the picture
// says what it shows (object, charts, tiles, the last Auto UV's figures), so the panel's
// content is not conveyed by the picture alone: the line is a Tab stop that screen readers
// read (makeKeyboardReadable), and the picture carries the same text as its accessible
// description. Tile borders are dashed and labelled, so they are told from chart edges by
// pattern and text as well as colour; the colours are the palette's text on its base
// (WCAG contrast in every theme the palette defines).
//
// The meshes are read on the UI thread under the viewport's mesh lock, tried for 100 ms
// (VulkanViewport::tryLockMeshes); if a job holds it, the panel tries again shortly.

#include <QDockWidget>
#include <QImage>
#include <QLineF>
#include <QRect>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <vector>

class QLabel;

namespace cumadh::app {

class LevelController;
class UvController;
class VulkanViewport;

class UvLayoutView final : public QWidget {
    Q_OBJECT

  public:
    explicit UvLayoutView(QWidget* parent);

    // `edges` in UV space; `tiles` in tile units (x, y: the lowest tile's u and v; width,
    // height: how many tiles across and up). Empty edges: no UVs.
    void setLayout(std::vector<QLineF> edges, QRect tiles);
    const std::vector<QLineF>& edges() const { return m_edges; }
    QRect tiles() const { return m_tiles; }
    // The picture as drawn now (the smoke test saves it).
    QImage picture();

    QSize sizeHint() const override { return {320, 320}; }

  protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

  private:
    void redraw();

    std::vector<QLineF> m_edges;
    QRect m_tiles{0, 0, 1, 1};
    QImage m_cache;
    bool m_stale = true;
};

class UvLayoutDock final : public QDockWidget {
    Q_OBJECT

  public:
    UvLayoutDock(VulkanViewport* viewport, LevelController* levels, UvController* uv, QWidget* parent);

    // Reads the target object's UVs again (now, or shortly if the meshes are busy).
    void refresh();
    QString summary() const;
    UvLayoutView* view() const { return m_view; }

  protected:
    void showEvent(QShowEvent* event) override;

  private:
    VulkanViewport* m_viewport;
    LevelController* m_levels;
    UvController* m_uv;
    QLabel* m_summary = nullptr;
    UvLayoutView* m_view = nullptr;
    QTimer m_retry;
};

} // namespace cumadh::app
