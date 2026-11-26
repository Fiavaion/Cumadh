#pragma once

// A curve editor for sculpt::FalloffCurve (ARCHITECTURE §5: the app/ widget edits the
// same struct the sculpt engine uses): the brush falloff (MUDBOX_PARITY §4) and the
// Size / Strength on Pressure mappings (§3), which use the same curve type.
//
// §4: "drag points, add on click, delete with Delete, reset. Up to 8 points." The curve
// is drawn as the engine evaluates it (Catmull-Rom as y = f(x), falloff_curve.h), with
// its control points; the first and last points stay on the left and right borders and
// move only up and down. With a preview (falloff curves) a disc beside the graph shows
// the brush's footprint: the weight from centre to edge as shades from white (full
// weight) to black (none), like the stamps, in every colour theme (taking the text and
// background colours inverted it in the Light theme, QA 2026-10).
//
// Mouse: press a point to select and drag it; press elsewhere in the graph to add a
// point there (up to kMaxPoints) and drag it; right-click an inner point to delete it.
//
// Keyboard (fully operable without a pointer; .claude/rules/accessibility.md):
//   Tab / Shift+Tab   next / previous point; past the last (first) point focus moves on
//                     to the next (previous) control, so there is no trap
//   Home / End        first / last point
//   Up / Down         move the selected point by 0.01 in y (Shift: 0.1)
//   Left / Right      move an inner point by 0.01 in x (Shift: 0.1), never past its
//                     neighbours
//   Insert, +         add a point halfway to the next point (to the previous one from
//                     the last point), on the curve, and select it
//   Delete, Backspace, -  delete the selected inner point
// The focused editor draws a frame in the highlight colour, the selected point as a
// larger ring, and the selected point's values as text (not colour alone). Screen
// readers get the same through the accessible description (summary()), and the
// selected point through the accessible value interface (value: its y, 0 to 1; value
// text: "Point 2 of 4: distance 0.50, weight 0.25"). Every edit and every change of the
// selected point raises QAccessibleValueChangeEvent, which screen readers announce for
// the focused control, and DescriptionChanged.

#include "sculpt/falloff_curve.h"

#include <QString>
#include <QWidget>

#include <vector>

namespace cumadh::app {

class CurveEditor final : public QWidget {
    Q_OBJECT

  public:
    static constexpr int kMaxPoints = static_cast<int>(sculpt::FalloffCurve::kMaxPoints);
    static constexpr float kStep = 0.01f;     // arrow keys
    static constexpr float kLargeStep = 0.1f; // Shift+arrow keys
    static constexpr float kMinGap = 0.01f;   // between neighbouring points' x

    explicit CurveEditor(QWidget* parent = nullptr);

    // `title` names the curve ("Falloff curve"); `xName` and `yName` its axes
    // ("distance from centre", "weight"). All are user-visible (translated) text.
    void setLabels(const QString& title, const QString& xName, const QString& yName);
    // Shows the footprint disc beside the graph (falloff curves).
    void setPreviewDisc(bool on);
    // Where the disc is drawn, in widget coordinates (empty without it).
    QRectF previewDiscRect() const;

    sculpt::FalloffCurve curve() const;
    // Replaces the curve (not an edit: curveEdited is not emitted). Keeps the selected
    // point's index where it still exists.
    void setCurve(const sculpt::FalloffCurve& curve);

    int selectedPoint() const { return m_selected; }
    int pointCount() const { return static_cast<int>(m_points.size()); }
    // The selected point's y (the accessible value), and setting it as an edit (a
    // screen reader's value setter; clamped to [0, 1]).
    float selectedValue() const;
    void setSelectedValue(float y);

    // One line for screen readers and the UI checks: the curve, the selected point
    // and how to operate the editor.
    QString summary() const;
    // The selected point and its values ("Point 2 of 4: distance 0.50, weight 0.25"),
    // drawn under the focused graph and read as the accessible value text.
    QString selectedText() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

  signals:
    // The user changed the curve (drag, key or mouse add/delete).
    void curveEdited(const sculpt::FalloffCurve& curve);

  protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool focusNextPrevChild(bool next) override;

  private:
    // The graph's area in widget coordinates, and conversions to and from curve space.
    QRectF plotRect() const;
    QPointF toWidget(Vec2 point) const;
    Vec2 toCurve(QPointF pixel) const;
    int pointAt(QPointF pixel) const; // -1 if none is close

    void select(int index);
    // Moves point `index` to `target`, clamped: y to [0,1]; x to between its
    // neighbours (kMinGap apart), and unchanged for the end points.
    void movePoint(int index, Vec2 target);
    // Adds a point at `x` on the curve (or at `y` if given); returns its index, or -1 if
    // the curve is full or x is too close to a point.
    int addPoint(float x, float y);
    void addPointAfterSelected();
    void deleteSelected();
    void edited(); // repaint, tell screen readers, emit curveEdited
    // Tells screen readers the selected point or its value changed.
    void announce();

    std::vector<Vec2> m_points{{0.0f, 1.0f}, {1.0f, 0.0f}};
    int m_selected = 0;
    bool m_dragging = false;
    bool m_previewDisc = false;
    QString m_title;
    QString m_xName;
    QString m_yName;
};

} // namespace cumadh::app
