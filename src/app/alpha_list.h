#pragma once

// The items the Stamps and Stencils libraries show (MUDBOX_PARITY §5 library panels): a "None"
// item, then one per image of an AlphaShelf with its picture, its name, its description (as
// tooltip and accessible description) and the index's tags (searched). Shown by a LibraryView
// (library_view.h).

#include "app/library_view.h"

#include <QString>

#include <vector>

namespace cumadh::app {

class AlphaShelf;

std::vector<LibraryItem> alphaLibraryItems(const AlphaShelf& shelf, const QString& noneText);

} // namespace cumadh::app
