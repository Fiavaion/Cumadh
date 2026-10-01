#pragma once

// Check boxes in selected list rows (.claude/rules/accessibility.md: 3:1 for UI
// components; "no colour-only cues"). The Objects and Layers panels show each row's
// visibility as an item check box. On a selected row the item delegate paints the
// selection fill and draws the row's text in black or white for that fill
// (item_delegate.h); the check box must still show whether it is checked.
//
// checkSelectedCheckBoxes renders the current row of `view` (which must be a checkable
// row) selected and focused, once checked and once unchecked, and measures the check
// indicator: the checked box must hold a mark, enough pixels at 3:1 or more against the
// box's own fill (the colour most of its middle has), and enough pixels must differ by
// 3:1 or more between checked and unchecked. An accent-filled box without its mark (the
// Windows 11 style's animated mark at zero width) passes the second test but not the
// first: on a selected row it reads as an empty box. The row's state is restored
// afterwards. Returns a failure message, or an empty string; `note` receives the
// measurements. With an `outputDirectory` the two renderings are saved as
// check_<name>_{checked,unchecked}.png.

#include <QString>

class QListWidget;

namespace cre::app {

QString checkSelectedCheckBoxes(QListWidget* view, const QString& name, const QString& outputDirectory,
                                QString& note);

} // namespace cre::app
