#pragma once

// The thumbnail list the Stamps and Stencils panels share (MUDBOX_PARITY §5 library
// panels): a "None" row, then one row per image of an AlphaShelf with its thumbnail, its
// name, and its description as tooltip and accessible description. Arrow keys move the
// current row, which is the choice; the item delegate draws a visible selection and
// focus frame (item_delegate.h).

#include <QString>

class QListWidget;
class QWidget;

namespace cumadh::app {

class AlphaShelf;

QListWidget* makeAlphaList(QWidget* parent, const QString& accessibleName);
// Refills the list (keeping the signals quiet); the row of each image holds its name.
void fillAlphaList(QListWidget* list, const AlphaShelf& shelf, const QString& noneText);
// Makes the row of `name` current ("None" for an empty or unknown name).
void selectAlphaRow(QListWidget* list, const QString& name);
// The name in `row`; empty for "None" or no row.
QString alphaNameAt(const QListWidget* list, int row);

} // namespace cumadh::app
