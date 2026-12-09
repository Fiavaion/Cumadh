#include "app/dock_checks.h"

#include "app/main_window.h"
#include "app/properties/brush_section.h"
#include "app/properties/collapsible_section.h"
#include "app/properties/stroke_section.h"
#include "app/properties_dock.h"
#include "app/stroke_controller.h"
#include "sculpt/ops/brush_op.h"

#include <QApplication>
#include <QCheckBox>
#include <QDockWidget>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>

#include <cmath>

namespace cumadh::app {
namespace {

void settle() {
    for (int i = 0; i < 5; ++i) {
        QApplication::processEvents();
    }
}

QDockWidget* dockOf(QWidget* widget) {
    for (QWidget* w = widget; w != nullptr; w = w->parentWidget()) {
        if (auto* dock = qobject_cast<QDockWidget*>(w)) {
            return dock;
        }
    }
    return nullptr;
}

// Alt+letter as the keyboard sends it (LESSON-TEST-009: a sent press goes through the
// shortcut map first, where the label's mnemonic lives).
void sendMnemonic(QWidget* target, const QKeySequence& mnemonic) {
    const QKeyCombination combination = mnemonic[0];
    QKeyEvent press(QEvent::KeyPress, combination.key(), combination.keyboardModifiers());
    QCoreApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, combination.key(), combination.keyboardModifiers());
    QCoreApplication::sendEvent(target, &release);
    settle();
}

QSpinBox* spinBoxNamed(MainWindow* window, const QString& accessibleName) {
    for (QSpinBox* box : window->findChildren<QSpinBox*>()) {
        if (box->accessibleName() == accessibleName) {
            return box;
        }
    }
    return nullptr;
}

} // namespace

void checkMnemonicFocusInView(MainWindow* window, QStringList& notes, QStringList& failures) {
    // Qt gives no mnemonics where the platform has none (macOS: QKeySequence::mnemonic is
    // empty there), so there is nothing to reach: ask Qt rather than naming platforms here.
    if (QKeySequence::mnemonic(QStringLiteral("&x")).isEmpty()) {
        notes << QStringLiteral("mnemonics into scrolling panels: none on this platform");
        return;
    }
    const QSize savedSize = window->size();
    // Every Properties section expanded, so the collapsed ones' mnemonics (Alt+H String length,
    // Alt+Y Mirror type) are reached too; as they were afterwards.
    PropertiesDock* properties = window->propertiesDock();
    bool expanded[PropertiesDock::kSectionCount] = {};
    for (int i = 0; i < PropertiesDock::kSectionCount; ++i) {
        CollapsibleSection* section = properties->section(static_cast<PropertiesDock::Section>(i));
        expanded[i] = section->isExpanded();
        section->setExpanded(true);
    }
    window->resize(savedSize.width(), 480); // short: the panels scroll
    settle();
    int reached = 0;
    int scrolled = 0;
    for (QScrollArea* area : window->findChildren<QScrollArea*>()) {
        QDockWidget* dock = dockOf(area);
        if (dock == nullptr || area->widget() == nullptr || area->window() != window) {
            continue;
        }
        dock->show();
        dock->raise();
        settle();
        QScrollBar* bar = area->verticalScrollBar();
        for (QLabel* label : area->widget()->findChildren<QLabel*>()) {
            QWidget* buddy = label->buddy();
            const QKeySequence mnemonic = QKeySequence::mnemonic(label->text());
            if (buddy == nullptr || mnemonic.isEmpty() || !buddy->isVisible() || !buddy->isEnabled()) {
                continue;
            }
            // Start from the panel's far end from the control, focus outside the panel.
            const int y = buddy->mapTo(area->widget(), QPoint(0, 0)).y();
            bar->setValue(y > area->widget()->height() / 2 ? bar->minimum() : bar->maximum());
            window->centralWidget()->setFocus(Qt::OtherFocusReason);
            settle();
            const int before = bar->value();
            sendMnemonic(window, mnemonic);
            const QString name = label->text().remove(QLatin1Char('&'));
            if (!buddy->hasFocus()) {
                failures << QStringLiteral("%1 did not move focus to '%2'")
                                .arg(mnemonic.toString(QKeySequence::NativeText), name);
                continue;
            }
            ++reached;
            scrolled += bar->value() != before ? 1 : 0;
            const QRect inViewport(buddy->mapTo(area->viewport(), QPoint(0, 0)), buddy->size());
            if (!area->viewport()->rect().contains(inViewport)) {
                failures << QStringLiteral("after %1 the focused '%2' is outside its panel's visible area")
                                .arg(mnemonic.toString(QKeySequence::NativeText), name);
            }
            const QRect inWindow(buddy->mapTo(window, QPoint(0, 0)), buddy->size());
            for (QDockWidget* other : window->findChildren<QDockWidget*>()) {
                if (other != dock && other->isVisible() && !other->isFloating() &&
                    other->geometry().intersects(inWindow)) {
                    failures << QStringLiteral("after %1 the focused '%2' is under the %3 panel")
                                    .arg(mnemonic.toString(QKeySequence::NativeText), name,
                                         other->windowTitle());
                }
            }
        }
    }
    notes << QStringLiteral("mnemonics into scrolling panels: %1 reached, %2 needed a scroll")
                 .arg(reached)
                 .arg(scrolled);
    if (scrolled == 0) {
        failures << QStringLiteral(
            "no mnemonic needed a panel to scroll: the focus-in-view check proved nothing");
    }
    for (int i = 0; i < PropertiesDock::kSectionCount; ++i) {
        properties->section(static_cast<PropertiesDock::Section>(i))->setExpanded(expanded[i]);
    }
    window->resize(savedSize);
    settle();
}

void checkStrokeSettings(MainWindow* window, QStringList& notes, QStringList& failures) {
    // The Properties panel's Brush (Dab spacing) and Stroke sections, expanded (Stroke starts
    // collapsed) and as they were afterwards.
    PropertiesDock* properties = window->propertiesDock();
    CollapsibleSection* brushSection = properties->section(PropertiesDock::Section::Brush);
    CollapsibleSection* strokeSection = properties->section(PropertiesDock::Section::Stroke);
    const bool brushExpanded = brushSection->isExpanded();
    const bool strokeExpanded = strokeSection->isExpanded();
    properties->show();
    brushSection->setExpanded(true);
    strokeSection->setExpanded(true);
    settle();
    StrokeController* strokes = window->strokes();
    const sculpt::BrushKind brushBefore = strokes->brush();
    QSpinBox* spacing = spinBoxNamed(window, BrushSection::tr("Dab spacing, percent of the brush radius"));
    QSpinBox* distance =
        spinBoxNamed(window, StrokeSection::tr("Steady stroke string length in screen pixels"));
    QSpinBox* smoothing = spinBoxNamed(window, StrokeSection::tr("Stroke smoothing in screen pixels"));
    QCheckBox* steady = nullptr;
    for (QCheckBox* box : window->findChildren<QCheckBox*>()) {
        if (box->text() == StrokeSection::tr("Steady stro&ke")) {
            steady = box;
        }
    }
    if (spacing == nullptr || distance == nullptr || smoothing == nullptr || steady == nullptr ||
        !properties->isAncestorOf(spacing) || !properties->isAncestorOf(steady)) {
        failures << QStringLiteral("the Properties panel lacks a stroke setting control (spacing, steady "
                                   "stroke, string length or smoothing)");
        return;
    }
    for (QWidget* control : {static_cast<QWidget*>(spacing), static_cast<QWidget*>(steady),
                             static_cast<QWidget*>(distance), static_cast<QWidget*>(smoothing)}) {
        if (!(control->focusPolicy() & Qt::TabFocus)) {
            failures
                << QStringLiteral("stroke setting '%1' is not a Tab stop").arg(control->accessibleName());
        }
    }
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    const sculpt::BrushPreset sculptBefore = strokes->preset(sculpt::BrushKind::Sculpt);
    spacing->setValue(35);
    steady->setChecked(!sculptBefore.steadyStroke);
    distance->setValue(64);
    smoothing->setValue(12);
    const sculpt::BrushPreset& set = strokes->preset(sculpt::BrushKind::Sculpt);
    if (std::fabs(set.spacing - 0.35f) > 1e-6f || set.steadyStroke == sculptBefore.steadyStroke ||
        set.steadyStrokeDistance != 64.0f || set.smoothing != 12.0f) {
        failures << QStringLiteral("the stroke setting controls did not reach the Sculpt brush");
    }
    if (distance->isEnabled() != set.steadyStroke) {
        failures << QStringLiteral("the string length is not enabled exactly when Steady stroke is on");
    }
    // Per brush: another brush shows its own values, and Sculpt's come back.
    strokes->setBrush(sculpt::BrushKind::Smooth);
    const sculpt::BrushPreset& smooth = strokes->preset(sculpt::BrushKind::Smooth);
    if (spacing->value() != static_cast<int>(std::lround(smooth.spacing * 100.0f)) ||
        smoothing->value() != static_cast<int>(std::lround(smooth.smoothing)) ||
        steady->isChecked() != smooth.steadyStroke) {
        failures << QStringLiteral("the stroke setting controls do not follow the brush");
    }
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    if (spacing->value() != 35 || smoothing->value() != 12 || distance->value() != 64) {
        failures << QStringLiteral("the Sculpt brush did not keep its own stroke settings");
    }
    notes << QStringLiteral("stroke settings: spacing %1, steady %2 (%3), smoothing %4")
                 .arg(spacing->text(), steady->isChecked() ? QStringLiteral("on") : QStringLiteral("off"),
                      distance->text(), smoothing->text());
    // Back to the defaults for the steps after this one.
    strokes->setSpacing(sculptBefore.spacing);
    strokes->setSteadyStroke(sculptBefore.steadyStroke);
    strokes->setSteadyStrokeDistance(sculptBefore.steadyStrokeDistance);
    strokes->setSmoothing(sculptBefore.smoothing);
    strokes->setBrush(brushBefore);
    brushSection->setExpanded(brushExpanded);
    strokeSection->setExpanded(strokeExpanded);
}

} // namespace cumadh::app
