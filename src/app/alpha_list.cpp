#include "app/alpha_list.h"

#include "app/alpha_shelf.h"

#include <QCoreApplication>

namespace cumadh::app {

std::vector<LibraryItem> alphaLibraryItems(const AlphaShelf& shelf, const QString& noneText) {
    std::vector<LibraryItem> items;
    items.push_back(LibraryItem{QString(), noneText, noneText, {}, QImage()});
    for (const AlphaShelf::Item& image : shelf.items()) {
        LibraryItem item;
        item.name = image.name;
        item.text = image.name;
        item.description = image.user
                               ? QCoreApplication::translate("AlphaList", "Your image: %1").arg(image.path)
                               : image.description;
        item.tags = image.tags;
        // Twice the tile's size: sharp on a screen scaled up to 200 %.
        item.picture = image.image != nullptr ? alphaThumbnail(*image.image, 2 * LibraryView::kPictureSize)
                                              : image.thumbnail;
        items.push_back(std::move(item));
    }
    return items;
}

} // namespace cumadh::app
