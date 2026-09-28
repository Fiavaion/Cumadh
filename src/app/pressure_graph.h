#pragma once

// A small line chart of pen pressure over the last seconds, for the Tablet
// diagnostics panel (tablet_dock.h). It paints with the palette's text colour on the
// base colour, so it follows the colour theme and keeps the theme's text contrast.
//
// The chart is not the only place the values appear (the panel lists them as text),
// and screen readers get a Chart role with a one-line summary as its description.

#include <QString>
#include <QWidget>

#include <vector>

namespace cre::input {
class InputRecorder;
}

namespace cre::app {

class PressureGraph final : public QWidget {
    Q_OBJECT

  public:
    static constexpr double kSeconds = 3.0; // the time span shown

    explicit PressureGraph(QWidget* parent = nullptr);

    // Takes the samples of the last kSeconds before the latest one.
    void setSamples(const input::InputRecorder& recorder);

    // "Pressure over the last 3 s: lowest 0.12, highest 0.95", or a note that there
    // are no samples. Also the accessible description.
    QString summary() const;

    QSize sizeHint() const override { return {240, 90}; }
    QSize minimumSizeHint() const override { return {120, 60}; }

    // Makes QAccessible use PressureGraph's own interface (Chart role). Call once.
    static void installAccessibility();

  protected:
    void paintEvent(QPaintEvent* event) override;

  private:
    struct Point {
        double age; // seconds before the latest sample
        float pressure;
    };
    std::vector<Point> m_points; // oldest first
};

} // namespace cre::app
