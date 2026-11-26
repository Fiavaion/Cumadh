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
class QWidget;

namespace cumadh::app {

QString checkSelectedCheckBoxes(QListWidget* view, const QString& name, const QString& outputDirectory,
                                QString& note);

// A plain QCheckBox (a child of `parent`, made for the check and deleted after), drawn
// by the application's style (check_indicator.h), rendered checked and unchecked. The
// unchecked box's outline must reach 3:1 against the window colour around it (the
// Windows 11 style's own reaches 2.2:1) and its inside must be `parent`'s Base colour
// (not the accent Qt's dark check box palette brings), and the checked box must hold a tick of
// enough pixels at 3:1 or more against the box's fill, with the fill itself at 3:1 or
// more against the window colour. Returns a failure message or an empty string; `note`
// receives the measurements. With an `outputDirectory` the renderings are saved as
// check_plain_{checked,unchecked}.png.
QString checkPlainCheckBox(QWidget* parent, const QString& outputDirectory, QString& note);

} // namespace cumadh::app
