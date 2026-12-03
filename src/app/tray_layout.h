#pragma once

// The Sculpt Tools tray's brush buttons (MUDBOX_PARITY §1 tool trays, §3 brushes): a grid of
// equally wide cells, row by row in the order the buttons were added (the Tab order), with
// as many columns as the width allows, from `minColumns` to `maxColumns`, spread evenly over the
// fewest rows those columns need (18 tiles that fit 17 to a row sit nine and nine).
//
// QA 2026-10: the tray's fixed five columns set the right panel column's least width, so a
// window snapped to half a 1920 x 1080 screen could not keep a viewport. Wide (the full-width
// tool tray under the viewport, layout_presets.h), the tray takes its most columns, so its
// rows, and the tray, stay short; in a narrow window it reflows to fewer. The height follows
// the width (heightForWidth).
//
// Painting layout fix (2026-12-03): the cells keep their own width, left-aligned, and are never
// stretched across the row (the seven Paint Tools tiles were about 300 px wide each). Each tray
// keeps its own cell width: sharing the paint tiles' wider cell (79 px, set by the "Paint Brush"
// label) gave Sculpt Tools five rows at 640 px wide and the viewport about 110 px of height
// (lead's decision 2026-12-03). A tray that is behind another tab of its group (followDock) asks for one
// row's height only: Qt gives a tab group the tallest least height of all its panels, and a tray behind keeps
// the columns of whatever narrow place the last re-docking gave it (Sculpt Tools behind Paint
// Tools asked for six rows, so the Painting tray took 40 % of the window).

#include <QLayout>
#include <QList>

class QDockWidget;

namespace cumadh::app {

class TrayLayout final : public QLayout {
  public:
    // `preferredColumns` (0: the most) sets the size hint's width: a wide tray may take more
    // columns when it is given the room, but must not ask a main window's docks for it.
    TrayLayout(QWidget* parent, int minColumns, int maxColumns, int preferredColumns = 0);
    ~TrayLayout() override;

    void addItem(QLayoutItem* item) override;
    int count() const override;
    QLayoutItem* itemAt(int index) const override;
    QLayoutItem* takeAt(int index) override;

    Qt::Orientations expandingDirections() const override;
    bool hasHeightForWidth() const override;
    int heightForWidth(int width) const override;
    QSize sizeHint() const override; // at the preferred columns
    // As narrow as the fewest columns, and as tall as the rows at the columns laid out now:
    // the taller narrow tray as the least height always gave the Layers list a row less at
    // 1366 x 768, and the wide tray's as the least height let a narrow panel clip the last
    // rows (QA 2026-10 re-check, half a screen at 150 %).
    QSize minimumSize() const override;
    void setGeometry(const QRect& rect) override;

    // The columns used at `width` (the layout's whole width, margins included).
    int columnsFor(int width) const;

    // The tray is the panel `dock`: while the dock is not in view (closed, or behind another tab
    // of its group) its least height is one row's.
    void followDock(QDockWidget* dock);
    // The width and height every item is laid out at: the largest item's size hint.
    QSize cell() const;

  private:
    QSize sizeFor(int columns) const;
    void setInView(bool inView);

    QList<QLayoutItem*> m_items;
    int m_minColumns;
    int m_maxColumns;
    int m_preferredColumns;
    int m_columns;        // as last laid out (the most until then)
    bool m_inView = true; // a tray that follows no dock is always in view
};

} // namespace cumadh::app
