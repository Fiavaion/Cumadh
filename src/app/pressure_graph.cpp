#include "app/pressure_graph.h"

#include "core/input/input_recorder.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace cumadh::app {
namespace {

// The chart's accessibility: role Chart, the summary as the description.
class PressureGraphAccessible final : public QAccessibleWidget {
  public:
    explicit PressureGraphAccessible(QWidget* widget) : QAccessibleWidget(widget, QAccessible::Chart) {}

    QString text(QAccessible::Text t) const override {
        if (t == QAccessible::Description) {
            return static_cast<const PressureGraph*>(widget())->summary();
        }
        return QAccessibleWidget::text(t);
    }
};

QAccessibleInterface* accessibleFactory(const QString& className, QObject* object) {
    if (className == QLatin1String("cumadh::app::PressureGraph") && object != nullptr &&
        object->isWidgetType()) {
        return new PressureGraphAccessible(static_cast<QWidget*>(object));
    }
    return nullptr;
}

} // namespace

PressureGraph::PressureGraph(QWidget* parent) : QWidget(parent) {
    // QAccessible asks the factory for an interface for every widget; install it once.
    static const bool factoryInstalled = [] {
        QAccessible::installFactory(&accessibleFactory);
        return true;
    }();
    Q_UNUSED(factoryInstalled);
    setAccessibleName(tr("Pressure graph"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(minimumSizeHint().height());
}

void PressureGraph::setSamples(const input::InputRecorder& recorder) {
    m_points.clear();
    if (!recorder.empty()) {
        const double latest = recorder.latest().timeSeconds;
        std::size_t first = recorder.size();
        while (first > 0 && latest - recorder.at(first - 1).timeSeconds <= kSeconds) {
            --first;
        }
        for (std::size_t i = first; i < recorder.size(); ++i) {
            const input::PointerSample& sample = recorder.at(i);
            m_points.push_back({latest - sample.timeSeconds, sample.pressure});
        }
    }
    update();
    if (QAccessible::isActive()) {
        QAccessibleEvent event(this, QAccessible::DescriptionChanged);
        QAccessible::updateAccessibility(&event);
    }
}

QString PressureGraph::summary() const {
    if (m_points.empty()) {
        return tr("No pen or mouse input yet");
    }
    const auto [lowest, highest] =
        std::minmax_element(m_points.begin(), m_points.end(),
                            [](const Point& a, const Point& b) { return a.pressure < b.pressure; });
    const QLocale locale;
    return tr("Pressure over the last %1 s: lowest %2, highest %3")
        .arg(locale.toString(kSeconds, 'f', 0), locale.toString(lowest->pressure, 'f', 2),
             locale.toString(highest->pressure, 'f', 2));
}

void PressureGraph::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    painter.fillRect(rect(), palette().color(QPalette::Base));

    // Frame and a mid line at pressure 0.5, in the palette's text colour so they keep
    // the theme's contrast (a UI component needs 3:1 against the background).
    const QColor ink = palette().color(QPalette::Text);
    QPen framePen(ink, 1.0);
    painter.setPen(framePen);
    painter.drawRect(area);
    framePen.setStyle(Qt::DotLine);
    painter.setPen(framePen);
    painter.drawLine(QPointF(area.left(), area.center().y()), QPointF(area.right(), area.center().y()));

    if (m_points.empty()) {
        return;
    }
    // Newest on the right; pressure 1 at the top, inset so a trace at 0 or 1 stays
    // clear of the frame.
    const QRectF plot = area.adjusted(4.0, 5.0, -4.0, -5.0);
    const auto toPixel = [&plot](const Point& p) {
        const double x = plot.right() - (p.age / kSeconds) * plot.width();
        const double y = plot.bottom() - static_cast<double>(p.pressure) * plot.height();
        return QPointF(x, y);
    };
    QPainterPath path(toPixel(m_points.front()));
    for (std::size_t i = 1; i < m_points.size(); ++i) {
        path.lineTo(toPixel(m_points[i]));
    }
    painter.setPen(QPen(ink, 2.0));
    painter.drawPath(path);
    painter.setBrush(ink);
    painter.drawEllipse(toPixel(m_points.back()), 3.0, 3.0); // the latest sample
}

} // namespace cumadh::app
