#pragma once

// Every dialog and secondary window fits the smallest screen Cumadh targets: 1920×1080 at
// 150 % scaling, the lab PCs, which is 1280×720 logical pixels (QA pass 2026-10: Freeze
// by Curvature was 1310 wide, its explanation not wrapped, and Extract Texture Maps 757
// tall). Run by `cumadh --smoke-nav` with the other UI checks (smoke_ui_checks.h).
//
// Each dialog is built as its command builds it, shown, measured with its window frame
// and closed. The ones a command runs modally (the input dialogs) are opened through
// their menu command and measured from inside their event loop.

#include <QSize>
#include <QStringList>

namespace cumadh::app {

class MainWindow;

// 1920×1080 at 150 %, in logical pixels.
inline constexpr QSize kSmallestScreen{1280, 720};

// Appends one failure per dialog whose frame is wider or taller than kSmallestScreen (or
// that did not open), and one note per dialog with its measured size. With an
// `outputDirectory`, each dialog is also saved there as dialog_<name>.png.
void checkDialogsFit(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                     QStringList& failures);

} // namespace cumadh::app
