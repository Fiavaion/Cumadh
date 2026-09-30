#include "app/curve_editor.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QKeyEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <string>

namespace cre::app {
namespace {

constexpr double kMargin = 8.0;      // around the graph, logical pixels
constexpr double kPickRadius = 8.0;  // a press this close to a point takes it
constexpr double kPointRadius = 3.5; // control points
constexpr double kSelectedRadius = 6.0;
constexpr double kDiscGap = 10.0; // between the graph and the preview disc
constexpr int kCurveSamples = 128;

// The editor's accessibility: role Chart (as the pressure graph), its title as the
// name, summary() as the description, and the selected point as the value.
class CurveEditorAccessible final : public QAccessibleWidget, public QAccessibleValueInterface {
  public:
    explicit CurveEditorAccessible(QWidget* widget) : QAccessibleWidget(widget, QAccessible::Chart) {}

    void* interface_cast(QAccessible::InterfaceType type) override {
        if (type == QAccessible::ValueInterface) {
            return static_cast<QAccessibleValueInterface*>(this);
        }
        return QAccessibleWidget::interface_cast(type);
    }

    QString text(QAccessible::Text t) const override {
        if (t == QAccessible::Description) {
            return editor()->summary();
        }
        if (t == QAccessible::Value) {
            return editor()->selectedText();
        }
        return QAccessibleWidget::text(t);
    }

    QVariant currentValue() const override { return static_cast<double>(editor()->selectedValue()); }
    void setCurrentValue(const QVariant& value) override {
        const_cast<CurveEditor*>(editor())->setSelectedValue(value.toFloat());
    }
    QVariant maximumValue() const override { return 1.0; }
    QVariant minimumValue() const override { return 0.0; }
    QVariant minimumStepSize() const override { return static_cast<double>(CurveEditor::kStep); }

  private:
    const CurveEditor* editor() const { return static_cast<const CurveEditor*>(widget()); }
};

QAccessibleInterface* accessibleFactory(const QString& className, QObject* object) {
    if (className == QLatin1String("cre::app::CurveEditor") && object != nullptr && object->isWidgetType()) {
        return new CurveEditorAccessible(static_cast<QWidget*>(object));
    }
    return nullptr;
}

QString number(float value) { return QLocale().toString(static_cast<double>(value), 'f', 2); }

} // namespace

CurveEditor::CurveEditor(QWidget* parent) : QWidget(parent) {
    static const bool factoryInstalled = [] {
        QAccessible::installFactory(&accessibleFactory);
        return true;
    }();
    Q_UNUSED(factoryInstalled);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(minimumSizeHint().height());
    setLabels(tr("Curve"), tr("x"), tr("y"));
}

void CurveEditor::setLabels(const QString& title, const QString& xName, const QString& yName) {
    m_title = title;
    m_xName = xName;
    m_yName = yName;
    setAccessibleName(title);
    update();
}

void CurveEditor::setPreviewDisc(bool on) {
    m_previewDisc = on;
    update();
}

sculpt::FalloffCurve CurveEditor::curve() const {
    std::string error;
    const std::optional<sculpt::FalloffCurve> curve = sculpt::FalloffCurve::fromPoints(m_points, error);
    return curve ? *curve : sculpt::FalloffCurve(); // the editor keeps its points valid
}

void CurveEditor::setCurve(const sculpt::FalloffCurve& curve) {
    const std::span<const Vec2> points = curve.points();
    m_points.assign(points.begin(), points.end());
    m_selected = std::clamp(m_selected, 0, pointCount() - 1);
    m_dragging = false;
    update();
    announce();
}

float CurveEditor::selectedValue() const { return m_points[static_cast<std::size_t>(m_selected)].y; }

void CurveEditor::setSelectedValue(float y) {
    const Vec2 p = m_points[static_cast<std::size_t>(m_selected)];
    movePoint(m_selected, Vec2{p.x, y});
    edited();
}

QString CurveEditor::selectedText() const {
    const Vec2 p = m_points[static_cast<std::size_t>(m_selected)];
    return tr("Point %1 of %2: %3 %4, %5 %6")
        .arg(m_selected + 1)
        .arg(pointCount())
        .arg(m_xName, number(p.x), m_yName, number(p.y));
}

void CurveEditor::announce() {
    if (!QAccessible::isActive()) {
        return;
    }
    // The value event is what screen readers announce for the focused control; the
    // description (summary()) changes with it.
    QAccessibleValueChangeEvent value(this, static_cast<double>(selectedValue()));
    QAccessible::updateAccessibility(&value);
    QAccessibleEvent description(this, QAccessible::DescriptionChanged);
    QAccessible::updateAccessibility(&description);
}

QString CurveEditor::summary() const {
    const Vec2 p = m_points[static_cast<std::size_t>(m_selected)];
    return tr("%1 with %2 points. Point %3 of %4 selected: %5 %6, %7 %8. "
              "Tab and Shift+Tab choose a point, the arrow keys move it (with Shift in larger steps), "
              "Insert adds a point and Delete removes one.")
        .arg(m_title)
        .arg(pointCount())
        .arg(m_selected + 1)
        .arg(pointCount())
        .arg(m_xName, number(p.x), m_yName, number(p.y));
}

QSize CurveEditor::sizeHint() const { return {260, 150}; }
QSize CurveEditor::minimumSizeHint() const { return {170, 120}; }

QRectF CurveEditor::plotRect() const {
    // The bottom line holds the selected point's values when focused.
    const double textHeight = fontMetrics().height() + 4.0;
    QRectF area = QRectF(rect()).adjusted(kMargin, kMargin, -kMargin, -kMargin - textHeight);
    if (m_previewDisc) {
        area.setRight(area.right() - area.height() - kDiscGap);
    }
    return area;
}

QPointF CurveEditor::toWidget(Vec2 point) const {
    const QRectF plot = plotRect();
    return {plot.left() + point.x * plot.width(), plot.bottom() - point.y * plot.height()};
}

Vec2 CurveEditor::toCurve(QPointF pixel) const {
    const QRectF plot = plotRect();
    return Vec2{static_cast<float>((pixel.x() - plot.left()) / std::max(plot.width(), 1.0)),
                static_cast<float>((plot.bottom() - pixel.y()) / std::max(plot.height(), 1.0))};
}

int CurveEditor::pointAt(QPointF pixel) const {
    int nearest = -1;
    double best = kPickRadius;
    for (int i = 0; i < pointCount(); ++i) {
        const QPointF d = toWidget(m_points[static_cast<std::size_t>(i)]) - pixel;
        const double distance = std::hypot(d.x(), d.y());
        if (distance <= best) {
            best = distance;
            nearest = i;
        }
    }
    return nearest;
}

void CurveEditor::select(int index) {
    const int clamped = std::clamp(index, 0, pointCount() - 1);
    if (clamped != m_selected) {
        m_selected = clamped;
        update();
        announce();
    }
}

void CurveEditor::movePoint(int index, Vec2 target) {
    const auto i = static_cast<std::size_t>(index);
    Vec2& p = m_points[i];
    p.y = std::clamp(target.y, 0.0f, 1.0f);
    if (i > 0 && i + 1 < m_points.size()) {
        p.x = std::clamp(target.x, m_points[i - 1].x + kMinGap, m_points[i + 1].x - kMinGap);
    }
}

int CurveEditor::addPoint(float x, float y) {
    if (pointCount() >= kMaxPoints) {
        return -1;
    }
    std::size_t at = 1;
    while (at < m_points.size() && m_points[at].x < x) {
        ++at;
    }
    if (at >= m_points.size() || x - m_points[at - 1].x < kMinGap || m_points[at].x - x < kMinGap) {
        return -1; // on or beside an existing point (or outside the graph)
    }
    m_points.insert(m_points.begin() + static_cast<std::ptrdiff_t>(at), Vec2{x, std::clamp(y, 0.0f, 1.0f)});
    m_selected = static_cast<int>(at);
    return m_selected;
}

void CurveEditor::addPointAfterSelected() {
    const auto i = static_cast<std::size_t>(m_selected);
    const std::size_t a = i + 1 < m_points.size() ? i : i - 1; // the segment [a, a + 1]
    const float x = 0.5f * (m_points[a].x + m_points[a + 1].x);
    if (addPoint(x, curve().evaluate(x)) >= 0) {
        edited();
    }
}

void CurveEditor::deleteSelected() {
    if (m_selected <= 0 || m_selected + 1 >= pointCount()) {
        return; // the end points stay (a curve spans x = 0 to 1)
    }
    m_points.erase(m_points.begin() + m_selected);
    m_selected -= 1;
    edited();
}

void CurveEditor::edited() {
    update();
    announce();
    emit curveEdited(curve());
}

void CurveEditor::keyPressEvent(QKeyEvent* event) {
    const float step = (event->modifiers() & Qt::ShiftModifier) ? kLargeStep : kStep;
    const Vec2 p = m_points[static_cast<std::size_t>(m_selected)];
    switch (event->key()) {
    case Qt::Key_Home: select(0); break;
    case Qt::Key_End: select(pointCount() - 1); break;
    case Qt::Key_Up:
        movePoint(m_selected, Vec2{p.x, p.y + step});
        edited();
        break;
    case Qt::Key_Down:
        movePoint(m_selected, Vec2{p.x, p.y - step});
        edited();
        break;
    case Qt::Key_Right:
        movePoint(m_selected, Vec2{p.x + step, p.y});
        edited();
        break;
    case Qt::Key_Left:
        movePoint(m_selected, Vec2{p.x - step, p.y});
        edited();
        break;
    case Qt::Key_Insert:
    case Qt::Key_Plus:
    case Qt::Key_Equal: addPointAfterSelected(); break;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
    case Qt::Key_Minus: deleteSelected(); break;
    default: QWidget::keyPressEvent(event); return;
    }
    event->accept();
}

bool CurveEditor::focusNextPrevChild(bool next) {
    // Tab walks the points; past either end it leaves the editor as usual.
    if (hasFocus()) {
        const int target = m_selected + (next ? 1 : -1);
        if (target >= 0 && target < pointCount()) {
            select(target);
            return true;
        }
    }
    return QWidget::focusNextPrevChild(next);
}

void CurveEditor::focusInEvent(QFocusEvent* event) {
    if (event->reason() == Qt::TabFocusReason) {
        select(0);
    } else if (event->reason() == Qt::BacktabFocusReason) {
        select(pointCount() - 1);
    }
    QWidget::focusInEvent(event);
    update();
}

void CurveEditor::focusOutEvent(QFocusEvent* event) {
    m_dragging = false;
    QWidget::focusOutEvent(event);
    update();
}

void CurveEditor::mousePressEvent(QMouseEvent* event) {
    const QPointF pixel = event->position();
    const int hit = pointAt(pixel);
    if (event->button() == Qt::RightButton) {
        if (hit >= 0) {
            select(hit);
            deleteSelected();
        }
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    if (hit >= 0) {
        select(hit);
        m_dragging = true;
        return;
    }
    if (!plotRect().adjusted(-kPickRadius, -kPickRadius, kPickRadius, kPickRadius).contains(pixel)) {
        return;
    }
    const Vec2 at = toCurve(pixel);
    if (addPoint(at.x, at.y) >= 0) { // §4 "add on click"
        m_dragging = true;
        edited();
    }
}

void CurveEditor::mouseMoveEvent(QMouseEvent* event) {
    if (m_dragging) {
        movePoint(m_selected, toCurve(event->position()));
        edited();
    }
}

void CurveEditor::mouseReleaseEvent(QMouseEvent*) { m_dragging = false; }

void CurveEditor::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), palette().color(QPalette::Base));
    const QColor ink = palette().color(QPalette::Text);
    const QColor highlight = palette().color(QPalette::Highlight);
    const QRectF plot = plotRect();

    // Frame and quarter lines in the text colour (a UI component needs 3:1).
    painter.setPen(QPen(ink, 1.0));
    painter.drawRect(plot);
    QPen gridPen(ink, 1.0, Qt::DotLine);
    painter.setPen(gridPen);
    for (int k = 1; k < 4; ++k) {
        const double x = plot.left() + plot.width() * k / 4.0;
        const double y = plot.top() + plot.height() * k / 4.0;
        painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
    }

    // The curve as the engine evaluates it.
    const sculpt::FalloffCurve shape = curve();
    QPainterPath path;
    for (int i = 0; i <= kCurveSamples; ++i) {
        const float x = static_cast<float>(i) / kCurveSamples;
        const QPointF p = toWidget(Vec2{x, shape.evaluate(x)});
        if (i == 0) {
            path.moveTo(p);
        } else {
            path.lineTo(p);
        }
    }
    painter.setPen(QPen(ink, 2.0));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);

    // Control points; the selected one a larger ring (shape, not colour alone).
    for (int i = 0; i < pointCount(); ++i) {
        const QPointF p = toWidget(m_points[static_cast<std::size_t>(i)]);
        if (i == m_selected) {
            painter.setPen(QPen(ink, 2.0));
            painter.setBrush(hasFocus() ? highlight : palette().color(QPalette::Base));
            painter.drawEllipse(p, kSelectedRadius, kSelectedRadius);
        } else {
            painter.setPen(QPen(ink, 1.0));
            painter.setBrush(ink);
            painter.drawEllipse(p, kPointRadius, kPointRadius);
        }
    }

    // The footprint: weight from the centre (1: ink) to the edge (0: background).
    if (m_previewDisc) {
        const double size = plot.height();
        const QRectF disc(plot.right() + kDiscGap, plot.top(), size, size);
        QRadialGradient gradient(disc.center(), size / 2.0);
        const QColor base = palette().color(QPalette::Base);
        for (int k = 0; k <= 16; ++k) {
            const float d = static_cast<float>(k) / 16.0f;
            const float w = shape.evaluate(d);
            QColor c;
            c.setRgbF(base.redF() + (ink.redF() - base.redF()) * w,
                      base.greenF() + (ink.greenF() - base.greenF()) * w,
                      base.blueF() + (ink.blueF() - base.blueF()) * w);
            gradient.setColorAt(d, c);
        }
        painter.setPen(QPen(ink, 1.0));
        painter.setBrush(gradient);
        painter.drawEllipse(disc);
    }

    // The selected point's values, and the focus frame, while focused.
    if (hasFocus()) {
        const QRectF textRect(kMargin, plot.bottom() + 2.0, width() - 2.0 * kMargin,
                              fontMetrics().height() + 2.0);
        painter.setPen(ink);
        const QString values = selectedText();
        painter.drawText(
            textRect, Qt::AlignLeft | Qt::AlignVCenter,
            fontMetrics().elidedText(values, Qt::ElideMiddle, static_cast<int>(textRect.width())));
        painter.setPen(QPen(highlight, 2.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0));
    }
}

} // namespace cre::app
