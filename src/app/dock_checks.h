#pragma once

// Checks of the Properties panel (properties_dock.h), run by `cumadh --smoke-nav` with the other
// UI checks (smoke_ui_checks.h; .claude/rules/accessibility.md).
//
// checkMnemonicFocusInView: with the window short enough that the panels scroll, every
// labelled control inside a scrolling panel is reached by its Alt mnemonic (sent through
// Qt's key path) from the far end of the panel, and must then lie wholly inside its
// panel's visible area and under no other dock (scroll_focus.h). At least one of them
// must have needed a scroll, or the check proved nothing.
//
// checkStrokeSettings: the Properties panel's Dab spacing (Brush section), Steady stroke,
// String length and Stroke smoothing controls (Stroke section) (MUDBOX_PARITY §3, PRD M2) are Tab stops with
// names, set the current brush's preset, and follow the brush when it changes (each
// brush keeps its own).

#include <QStringList>

namespace cumadh::app {

class MainWindow;

void checkMnemonicFocusInView(MainWindow* window, QStringList& notes, QStringList& failures);
void checkStrokeSettings(MainWindow* window, QStringList& notes, QStringList& failures);

} // namespace cumadh::app
