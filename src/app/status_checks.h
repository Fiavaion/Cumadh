#pragma once

// The status bar's tool line (status_bar.h ToolSummary; UI overhaul S6), run by the UI checks
// (smoke_ui_checks.h): it follows a brush, a stamp, a stencil-less state and a mirror change and
// the sculpt / paint mode switch, it has an accessible name, and it is made of words.
// checkToolSummaryFits runs at each narrow size (layout_checks.h): the line is on screen with
// the tool in it, and the object text keeps all its room.

#include <QStringList>

namespace cumadh::app {

class MainWindow;

// Leaves the brush, stamp, mirror and mode as they were.
void checkToolSummary(MainWindow* window, QStringList& notes, QStringList& failures);
void checkToolSummaryFits(MainWindow* window, const QString& where, QStringList& notes,
                          QStringList& failures);

} // namespace cumadh::app