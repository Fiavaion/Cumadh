#include "app/curve_editor_checks.h"

#include "app/curve_editor.h"
#include "app/falloff_dock.h"
#include "app/main_window.h"
#include "app/stroke_controller.h"

#include <QAccessible>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QKeyEvent>

#include <cmath>

namespace cre::app {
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

} // namespace

void checkCurveEditorKeyboard(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                              QStringList& failures) {
    FalloffDock* dock = window->falloffDock();
    CurveEditor* editor = dock->editor();
    StrokeController* strokes = window->strokes();
    const auto fail = [&failures](const QString& what) {
        failures << QStringLiteral("curve editor: ") + what;
    };

    dock->show();
    dock->raise();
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
    for (int i = 0; i < 5; ++i) {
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
    strokes->setFalloff(original); // leave the brush as it was for the later steps
}

} // namespace cre::app
