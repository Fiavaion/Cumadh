#include "app/alpha_list.h"

#include "app/alpha_shelf.h"
#include "app/item_delegate.h"

#include <QCoreApplication>
#include <QIcon>
#include <QListWidget>
#include <QPixmap>
#include <QSignalBlocker>

namespace cumadh::app {
namespace {

constexpr int kIconSize = 32; // logical pixels: thumbnails readable in a narrow panel
constexpr int kNameRole = Qt::UserRole;

} // namespace

QListWidget* makeAlphaList(QWidget* parent, const QString& accessibleName) {
    auto* list = new QListWidget(parent);
    list->setAccessibleName(accessibleName);
    list->setIconSize(QSize(kIconSize, kIconSize));
    list->setUniformItemSizes(true);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setMinimumHeight(4 * kIconSize);
    installItemDelegate(list); // a visible selection and focus frame
    return list;
}

void fillAlphaList(QListWidget* list, const AlphaShelf& shelf, const QString& noneText) {
    const QSignalBlocker blocker(list);
    list->clear();
    auto* none = new QListWidgetItem(noneText, list);
    none->setData(kNameRole, QString());
    for (const AlphaShelf::Item& image : shelf.items()) {
        auto* item = new QListWidgetItem(QIcon(QPixmap::fromImage(image.thumbnail)), image.name, list);
        item->setData(kNameRole, image.name);
        const QString description =
            image.user ? QCoreApplication::translate("AlphaList", "Your image: %1").arg(image.path)
                       : image.description;
        item->setToolTip(description);
        item->setData(Qt::AccessibleDescriptionRole, description);
    }
}

void selectAlphaRow(QListWidget* list, const QString& name) {
    for (int row = 0; row < list->count(); ++row) {
        if (list->item(row)->data(kNameRole).toString() == name) {
            list->setCurrentRow(row);
            return;
        }
    }
    list->setCurrentRow(0);
}

QString alphaNameAt(const QListWidget* list, int row) {
    const QListWidgetItem* item = list->item(row);
    return item != nullptr ? item->data(kNameRole).toString() : QString();
}

} // namespace cumadh::app
