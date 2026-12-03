#include "app/status_checks.h"

#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/status_bar.h"
#include "app/stroke_controller.h"
#include "app/symmetry_controller.h"

#include <QLabel>
#include <QStatusBar>

namespace cumadh::app {

void checkToolSummary(MainWindow* window, QStringList& notes, QStringList& failures) {
    ToolSummary* line = window->toolSummary();
    if (line == nullptr || !line->isVisible()) {
        failures << QStringLiteral("the status bar has no tool line");
        return;
    }
    StrokeController* strokes = window->strokes();
    PaintController* paint = window->paint();
    SymmetryController* symmetry = window->symmetry();
    const bool paintBefore = paint->paintMode();
    const sculpt::BrushKind brushBefore = strokes->brush();
    const sculpt::StampOptions stampBefore = strokes->activePreset().stamp;
    const SymmetryController::Choice mirrorBefore = symmetry->choice();
    paint->setPaintMode(false);

    const auto expect = [&](const QString& what, const QStringList& words) {
        const QString text = line->fullText();
        for (const QString& word : words) {
            if (!text.contains(word)) {
                failures << QStringLiteral("tool line after %1 is '%2', without '%3'").arg(what, text, word);
            }
        }
    };
    // A brush change.
    strokes->setBrush(sculpt::BrushKind::Smooth);
    expect(QStringLiteral("choosing Smooth"), {QStringLiteral("Sculpt"), QStringLiteral("Smooth")});
    // A stamp pick, then none again.
    sculpt::StampOptions stamp = strokes->activePreset().stamp;
    stamp.enabled = true;
    stamp.image = "Noise";
    strokes->setStamp(stamp);
    expect(QStringLiteral("picking the Noise stamp"), {QStringLiteral("Stamp: Noise")});
    stamp.enabled = false;
    strokes->setStamp(stamp);
    expect(QStringLiteral("turning the stamp off"), {QStringLiteral("Stamp: none")});
    // A mirror toggle.
    symmetry->setChoice(SymmetryController::Choice::WorldX);
    expect(QStringLiteral("mirror World X"), {QStringLiteral("Mirror: World X")});
    symmetry->setChoice(SymmetryController::Choice::Off);
    expect(QStringLiteral("mirror off"), {QStringLiteral("Mirror: off")});
    expect(QStringLiteral("no stencil"), {QStringLiteral("Stencil: none")});
    // The mode switch.
    paint->setPaintMode(true);
    expect(QStringLiteral("paint mode"), {QStringLiteral("Paint")});
    if (line->fullText().startsWith(QStringLiteral("Sculpt"))) {
        failures << QStringLiteral("the tool line still says Sculpt in paint mode: %1").arg(line->fullText());
    }
    paint->setPaintMode(false);
    expect(QStringLiteral("leaving paint mode"), {QStringLiteral("Sculpt")});

    // Words, with a name for a screen reader that has all of it.
    if (line->accessibleName().isEmpty() || !line->accessibleName().contains(line->fullText())) {
        failures << QStringLiteral("the tool line's accessible name '%1' is not its text")
                        .arg(line->accessibleName());
    }
    notes << QStringLiteral("status line: %1").arg(line->fullText());

    strokes->setBrush(brushBefore);
    strokes->setStamp(stampBefore);
    symmetry->setChoice(mirrorBefore);
    paint->setPaintMode(paintBefore);
}

void checkToolSummaryFits(MainWindow* window, const QString& where, QStringList& notes,
                          QStringList& failures) {
    ToolSummary* line = window->toolSummary();
    QLabel* level = window->levelIndicator();
    const QStatusBar* bar = window->statusBar();
    if (line == nullptr || level == nullptr) {
        return;
    }
    const QString shown = line->shownText();
    notes << QStringLiteral("%1: status line shows '%2' of '%3' (%4 px); object text %5 px of %6")
                 .arg(where, shown, line->fullText())
                 .arg(line->width())
                 .arg(level->width())
                 .arg(level->sizeHint().width());
    if (shown.isEmpty() || !line->isVisible()) {
        failures << QStringLiteral("%1: the status line shows nothing").arg(where);
    }
    // The object text is whole and inside the bar, to the right of the tool line.
    const QRect levelRect = level->geometry();
    if (!level->isVisible() || levelRect.width() < level->sizeHint().width() ||
        !bar->rect().contains(levelRect) || levelRect.left() < line->geometry().right()) {
        failures << QStringLiteral("%1: the status line pushes the object text off (%2 wide, needs %3)")
                        .arg(where)
                        .arg(levelRect.width())
                        .arg(level->sizeHint().width());
    }
}

} // namespace cumadh::app