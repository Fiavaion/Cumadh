#include "app/curve_editor_checks.h"

#include "app/curve_editor.h"
#include "app/main_window.h"
#include "app/properties/collapsible_section.h"
#include "app/properties/falloff_section.h"
#include "app/properties_dock.h"
#include "app/stroke_controller.h"

#include <QAccessible>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QKeyEvent>

#include <QImage>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace cumadh::app {
namespace {

// A key press and release sent to `widget` as the keyboard would (LESSON-TEST-009: a
// sent press is first offered to the shortcut map, like a typed one).
void press(QWidget* widget, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QKeyEvent down(QEvent::KeyPress, key, modifiers);
    QCoreApplication::sendEvent(widget, &down);
    QKeyEvent up(QEvent::KeyRelease, key, modifiers);
    QCoreApplication::sendEvent(widget, &up);
    QApplication::processEvents();
}

// The accessibility events raised while it is installed (checkCurveEditorKeyboard).
std::vector<std::pair<QAccessible::Event, QObject*>>* g_events = nullptr;

void recordEvent(QAccessibleEvent* event) {
    if (g_events != nullptr) {
        g_events->emplace_back(event->type(), event->object());
    }
}

} // namespace

void checkCurveEditorKeyboard(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                              QStringList& failures) {
    // The Properties panel's Falloff section, expanded (it is by default; the user may not have).
    PropertiesDock* properties = window->propertiesDock();
    FalloffSection* dock = properties->falloff();
    CurveEditor* editor = dock->editor();
    StrokeController* strokes = window->strokes();
    const auto fail = [&failures](const QString& what) {
        failures << QStringLiteral("curve editor: ") + what;
    };

    properties->show();
    properties->raise();
    properties->section(PropertiesDock::Section::Falloff)->setExpanded(true);
    window->activateWindow();
    dock->curveChooser()->setCurrentIndex(0); // the falloff
    const sculpt::FalloffCurve original = strokes->preset(strokes->brush()).falloff;
    const int points = editor->pointCount();

    editor->setFocus(Qt::TabFocusReason);
    QApplication::processEvents();
    if (!editor->hasFocus() || editor->selectedPoint() != 0) {
        fail(QStringLiteral("Tab into the editor does not select the first point"));
        return;
    }
    press(editor, Qt::Key_Tab);
    if (!editor->hasFocus() || editor->selectedPoint() != 1) {
        fail(QStringLiteral("Tab does not move to the second point"));
        return;
    }
    const float y0 = editor->curve().points()[1].y;
    // Screen readers hear the edits as value changes of the focused editor (M2 review
    // F6), not only as a changed description.
    std::vector<std::pair<QAccessible::Event, QObject*>> events;
    const bool wasActive = QAccessible::isActive();
    QAccessible::setActive(true);
    g_events = &events;
    const QAccessible::UpdateHandler previousHandler = QAccessible::installUpdateHandler(&recordEvent);
    press(editor, Qt::Key_Down);
    QAccessible::installUpdateHandler(previousHandler);
    g_events = nullptr;
    QAccessible::setActive(wasActive);
    const auto announced = [&](QAccessible::Event type) {
        for (const auto& [seen, object] : events) {
            if (seen == type && object == editor) {
                return true;
            }
        }
        return false;
    };
    if (!announced(QAccessible::ValueChanged) || !announced(QAccessible::DescriptionChanged)) {
        fail(QStringLiteral(
            "an edit did not raise a value change and a description change for screen readers"));
    }
    QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(editor);
    QAccessibleValueInterface* value = accessible != nullptr ? accessible->valueInterface() : nullptr;
    if (value == nullptr || std::fabs(value->currentValue().toFloat() - editor->selectedValue()) > 1e-6f ||
        accessible->text(QAccessible::Value) != editor->selectedText()) {
        fail(QStringLiteral("the accessible value is not the selected point"));
    }
    // M2 review F7: after an edit the Preset list says Custom.
    QComboBox* presets = dock->presetChooser();
    if (presets->currentIndex() != presets->count() - 1) {
        fail(QStringLiteral("the Preset list shows '%1' for an edited curve, not Custom")
                 .arg(presets->currentText()));
    }
    for (int i = 0; i < 4; ++i) {
        press(editor, Qt::Key_Down);
    }
    press(editor, Qt::Key_Down, Qt::ShiftModifier);
    const float y1 = editor->curve().points()[1].y;
    if (std::fabs((y0 - y1) - (5 * CurveEditor::kStep + CurveEditor::kLargeStep)) > 1e-4f) {
        fail(QStringLiteral("Down and Shift+Down moved the point by %1, not 0.15").arg(double(y0 - y1)));
    }
    if (!(strokes->preset(strokes->brush()).falloff == editor->curve())) {
        fail(QStringLiteral("the edit did not reach the current brush"));
    }
    const float x0 = editor->curve().points()[1].x;
    press(editor, Qt::Key_Right);
    if (!(editor->curve().points()[1].x > x0)) {
        fail(QStringLiteral("Right did not move the point"));
    }
    press(editor, Qt::Key_Insert);
    if (editor->pointCount() != points + 1 || editor->selectedPoint() != 2) {
        fail(QStringLiteral("Insert did not add and select a point"));
    }
    const QString description = QAccessible::queryAccessibleInterface(editor)->text(QAccessible::Description);
    if (description != editor->summary() ||
        !description.contains(QStringLiteral("%1 points").arg(points + 1))) {
        fail(QStringLiteral("the accessible description does not follow the edits: '%1'").arg(description));
    }
    notes << QStringLiteral("curve editor: %1").arg(description);
    if (!outputDirectory.isEmpty()) {
        editor->grab().save(QDir(outputDirectory).filePath(QStringLiteral("curve_editor_keyboard.png")));
    }
    press(editor, Qt::Key_Delete);
    if (editor->pointCount() != points) {
        fail(QStringLiteral("Delete did not remove the point"));
    }
    press(editor, Qt::Key_Home);
    press(editor, Qt::Key_Delete); // the end points stay
    if (editor->selectedPoint() != 0 || editor->pointCount() != points) {
        fail(QStringLiteral("Home or Delete on an end point misbehaved"));
    }
    press(editor, Qt::Key_End);
    press(editor, Qt::Key_Tab); // past the last point: on to the next control
    if (editor->hasFocus()) {
        fail(QStringLiteral("Tab past the last point keeps the focus (a keyboard trap)"));
    }
    editor->setFocus(Qt::TabFocusReason);
    press(editor, Qt::Key_Backtab, Qt::ShiftModifier); // before the first point: back out
    if (editor->hasFocus()) {
        fail(QStringLiteral("Shift+Tab before the first point keeps the focus (a keyboard trap)"));
    }
    // The Preset list follows the brush's falloff: a preset shows its own name.
    const auto& falloffs = sculpt::falloffPresets();
    strokes->setFalloff(falloffs[3].curve);
    if (dock->presetChooser()->currentIndex() != 3) {
        fail(QStringLiteral("the Preset list does not show the preset the curve equals"));
    }
    strokes->setFalloff(original); // leave the brush as it was for the later steps
}

QString checkFalloffPreview(MainWindow* window, QString& note) {
    FalloffSection* dock = window->propertiesDock()->falloff();
    CurveEditor* editor = dock->editor();
    dock->curveChooser()->setCurrentIndex(0); // the falloff, which has the disc
    const sculpt::FalloffCurve curve = editor->curve();
    const QRectF disc = editor->previewDiscRect();
    if (disc.isEmpty()) {
        return QStringLiteral("the falloff curve shows no preview disc");
    }
    const QImage image = editor->grab().toImage();
    const double scale = image.devicePixelRatio();
    // The centre, and a point a quarter of the radius in from the edge.
    const auto at = [&](double fromCentre) {
        const QPointF p = disc.center() + QPointF(fromCentre * disc.width() / 2.0, 0.0);
        return QColor(image.pixel(static_cast<int>(p.x() * scale), static_cast<int>(p.y() * scale)));
    };
    const QColor centre = at(0.0);
    const QColor outer = at(0.75);
    const auto grey = [](float weight) { return static_cast<int>(std::lround(255.0f * weight)); };
    const int expectedCentre = grey(std::clamp(curve.evaluate(0.0f), 0.0f, 1.0f));
    const int expectedOuter = grey(std::clamp(curve.evaluate(0.75f), 0.0f, 1.0f));
    note =
        QStringLiteral("falloff preview: centre %1 (expected grey %2), three quarters out %3 (expected %4)")
            .arg(centre.name())
            .arg(expectedCentre)
            .arg(outer.name())
            .arg(expectedOuter);
    // White is full weight and black none, whatever the theme; a few levels of slack for
    // the gradient's interpolation between its 17 stops.
    const auto near = [](const QColor& c, int value) {
        return std::abs(c.red() - value) <= 12 && std::abs(c.green() - value) <= 12 &&
               std::abs(c.blue() - value) <= 12;
    };
    return near(centre, expectedCentre) && near(outer, expectedOuter)
               ? QString()
               : QStringLiteral(
                     "the falloff preview does not show the weight as white (full) to black (none): ") +
                     note;
}

} // namespace cumadh::app
