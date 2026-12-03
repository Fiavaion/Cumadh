#include "app/library_view.h"

#include "app/app_settings.h"
#include "app/item_delegate.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QStandardItemModel>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace cumadh::app {
namespace {

constexpr int kNameRole = Qt::UserRole;
constexpr int kTileRole = Qt::UserRole + 1; // true for an item tile, false for a heading
constexpr int kSectionRole = Qt::UserRole + 2;
constexpr int kHeadingWidthRole = Qt::UserRole + 3; // a heading's text width with its padding
constexpr int kTextLines = 2;                       // the name under the picture: two lines, then elided
constexpr int kTilePadding = 6;                     // logical pixels around the picture and the name

bool isTile(const QModelIndex& index) { return index.isValid() && index.data(kTileRole).toBool(); }

QModelIndex firstTileOf(const QAbstractItemModel* model) {
    for (int row = 0; row < model->rowCount(); ++row) {
        if (const QModelIndex index = model->index(row, 0); isTile(index)) {
            return index;
        }
    }
    return {};
}

// The grid: arrows, Home and End move between item tiles only, skipping the headings, which a
// plain icon-mode QListView would stop on (they are not selectable).
class LibraryGrid final : public QListView {
  public:
    using QListView::QListView;

  protected:
    QModelIndex moveCursor(CursorAction action, Qt::KeyboardModifiers modifiers) override;

  private:
    QModelIndex firstTile(int from, int step) const;
    QModelIndex vertical(const QModelIndex& current, bool down) const;
};

QModelIndex LibraryGrid::firstTile(int from, int step) const {
    const QAbstractItemModel* items = model();
    for (int row = from; items != nullptr && row >= 0 && row < items->rowCount(); row += step) {
        const QModelIndex index = items->index(row, 0);
        if (isTile(index)) {
            return index;
        }
    }
    return {};
}

QModelIndex LibraryGrid::vertical(const QModelIndex& current, bool down) const {
    // The tile in the nearest row above or below, closest across.
    const QRect from = visualRect(current);
    QModelIndex best;
    int bestDy = INT_MAX;
    int bestDx = INT_MAX;
    for (int row = 0; row < model()->rowCount(); ++row) {
        const QModelIndex index = model()->index(row, 0);
        if (!isTile(index)) {
            continue;
        }
        const QRect to = visualRect(index);
        const int dy = down ? to.top() - from.top() : from.top() - to.top();
        if (dy <= from.height() / 2) {
            continue;
        }
        const int dx = std::abs(to.center().x() - from.center().x());
        if (dy < bestDy || (dy == bestDy && dx < bestDx)) {
            best = index;
            bestDy = dy;
            bestDx = dx;
        }
    }
    return best.isValid() ? best : current;
}

QModelIndex LibraryGrid::moveCursor(CursorAction action, Qt::KeyboardModifiers modifiers) {
    if (model() == nullptr || model()->rowCount() == 0) {
        return {};
    }
    const QModelIndex current = currentIndex();
    if (!isTile(current)) {
        const QModelIndex next = current.isValid() ? firstTile(current.row(), 1) : QModelIndex();
        return next.isValid() ? next : firstTile(0, 1);
    }
    const int row = current.row();
    const int last = model()->rowCount() - 1;
    QModelIndex moved;
    switch (action) {
    case MoveLeft:
    case MovePrevious: moved = firstTile(row - 1, -1); break;
    case MoveRight:
    case MoveNext: moved = firstTile(row + 1, 1); break;
    case MoveHome: moved = firstTile(0, 1); break;
    case MoveEnd: moved = firstTile(last, -1); break;
    case MoveUp:
    case MoveDown: moved = vertical(current, action == MoveDown); break;
    default: { // Page Up and Page Down: the list's own, then off a heading
        moved = QListView::moveCursor(action, modifiers);
        if (moved.isValid() && !isTile(moved)) {
            const int step = action == MovePageUp ? -1 : 1;
            QModelIndex tile = firstTile(moved.row(), step);
            moved = tile.isValid() ? tile : firstTile(moved.row(), -step);
        }
        break;
    }
    }
    return moved.isValid() ? moved : current;
}

// A five-pointed star, outlined: the favourite mark (a shape, not a colour).
void drawStar(QPainter& painter, QPointF centre, qreal radius) {
    QPainterPath star;
    for (int i = 0; i < 10; ++i) {
        const qreal r = (i % 2 == 0) ? radius : radius * 0.45;
        const qreal angle = (-90.0 + 36.0 * i) * std::numbers::pi / 180.0;
        const QPointF point = centre + QPointF(r * std::cos(angle), r * std::sin(angle));
        if (i == 0) {
            star.moveTo(point);
        } else {
            star.lineTo(point);
        }
    }
    star.closeSubpath();
    // White inside a black outline reads on any grey of the alpha pictures, light or dark.
    painter.setPen(QPen(Qt::black, 1.5));
    painter.setBrush(Qt::white);
    painter.drawPath(star);
}

// A tick in a disc: the "in use" mark.
void drawTick(QPainter& painter, QPointF centre, qreal radius) {
    painter.setPen(QPen(Qt::black, 1.5));
    painter.setBrush(Qt::white);
    painter.drawEllipse(centre, radius, radius);
    QPen pen(Qt::black, 2.0);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    QPainterPath tick;
    tick.moveTo(centre + QPointF(-radius * 0.5, 0.0));
    tick.lineTo(centre + QPointF(-radius * 0.1, radius * 0.4));
    tick.lineTo(centre + QPointF(radius * 0.55, -radius * 0.4));
    painter.drawPath(tick);
}

QPixmap tilePicture(const LibraryItem& item, bool favourite, bool inUse, qreal scale, const QColor& ink) {
    constexpr int side = LibraryView::kPictureSize;
    QPixmap pixmap(static_cast<int>(std::ceil(side * scale)), static_cast<int>(std::ceil(side * scale)));
    pixmap.setDevicePixelRatio(scale); // device pixels for the screen's scale: sharp at 150 %
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF box(0, 0, side, side);
    if (!item.picture.isNull()) {
        painter.drawImage(box, item.picture);
    } else {
        // "Nothing": a square with a stroke through it, in the text colour.
        const QRectF sign = box.adjusted(12, 12, -12, -12);
        painter.setPen(QPen(ink, 2.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(sign);
        painter.drawLine(sign.bottomLeft(), sign.topRight());
    }
    if (favourite) {
        drawStar(painter, QPointF(side - 11.0, 11.0), 10.0);
    }
    if (inUse) {
        drawTick(painter, QPointF(10.0, side - 10.0), 8.5);
    }
    return pixmap;
}

} // namespace

// ---- LibraryStore ----

LibraryStore::LibraryStore(QString key, QObject* parent) : QObject(parent), m_key(std::move(key)) {
    reload();
}

void LibraryStore::reload() {
    const QSettings settings = appSettings();
    m_favourites = settings.value(m_key + QStringLiteral("/favourites")).toStringList();
    m_recent = settings.value(m_key + QStringLiteral("/recent")).toStringList().mid(0, kRecentCount);
    emit changed();
}

void LibraryStore::save() const {
    QSettings settings = appSettings();
    settings.setValue(m_key + QStringLiteral("/favourites"), m_favourites);
    settings.setValue(m_key + QStringLiteral("/recent"), m_recent);
}

void LibraryStore::setFavourite(const QString& name, bool favourite) {
    if (name.isEmpty() || favourite == isFavourite(name)) {
        return;
    }
    if (favourite) {
        m_favourites << name;
    } else {
        m_favourites.removeAll(name);
    }
    save();
    emit changed();
}

void LibraryStore::prune(const QStringList& existing) {
    const auto gone = [&existing](const QString& name) { return !existing.contains(name); };
    const qsizetype before = m_favourites.size() + m_recent.size();
    m_favourites.erase(std::remove_if(m_favourites.begin(), m_favourites.end(), gone), m_favourites.end());
    m_recent.erase(std::remove_if(m_recent.begin(), m_recent.end(), gone), m_recent.end());
    if (m_favourites.size() + m_recent.size() != before) {
        save();
        emit changed();
    }
}

void LibraryStore::noteUsed(const QString& name) {
    if (name.isEmpty() || (!m_recent.isEmpty() && m_recent.front() == name)) {
        return;
    }
    m_recent.removeAll(name);
    m_recent.prepend(name);
    m_recent = m_recent.mid(0, kRecentCount);
    save();
    emit changed();
}

// ---- LibraryView ----

LibraryView::LibraryView(LibraryStore* store, const QString& accessibleName, QWidget* parent)
    : QWidget(parent), m_store(store), m_accessibleName(accessibleName) {
    m_search = new QLineEdit(this);
    m_search->setClearButtonEnabled(true);
    m_search->setPlaceholderText(tr("Search names and tags"));
    //: %1 the library, such as "Stamps"
    m_search->setAccessibleName(tr("Search %1").arg(accessibleName));
    m_search->setToolTip(tr("Show only the items whose name or tags hold every word typed. Down moves "
                            "into the pictures, Enter chooses the first, Esc clears the search"));

    m_model = new QStandardItemModel(this);
    auto* grid = new LibraryGrid(this);
    m_grid = grid;
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setMovement(QListView::Static);
    m_grid->setFlow(QListView::LeftToRight);
    m_grid->setWrapping(true);
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setUniformItemSizes(false); // headings are narrower than tiles
    m_grid->setSpacing(2);
    m_grid->setWordWrap(true);
    m_grid->setTextElideMode(Qt::ElideRight);
    m_grid->setIconSize(QSize(kPictureSize, kPictureSize));
    m_grid->setSelectionMode(QAbstractItemView::SingleSelection);
    m_grid->setDragDropMode(QAbstractItemView::NoDragDrop);
    m_grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_grid->setContextMenuPolicy(Qt::CustomContextMenu);
    m_grid->setAccessibleName(accessibleName);
    m_grid->setModel(m_model);
    installItemDelegate(m_grid); // a visible selection and focus frame
    m_grid->setMinimumHeight(tileSize().height() + 2 * m_grid->frameWidth() + 2 * m_grid->spacing());

    m_searchRow = new QHBoxLayout;
    m_searchRow->addWidget(m_search, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(m_searchRow);
    layout->addWidget(m_grid, 1);

    m_search->installEventFilter(this);
    m_grid->installEventFilter(this);
    m_grid->viewport()->installEventFilter(this); // its size: the headings' shape
    connect(m_search, &QLineEdit::textChanged, this, [this] {
        rebuild();
        if (!hasCurrent()) { // the first match, for Enter
            m_grid->setCurrentIndex(firstTileOf(m_model));
        }
    });
    connect(m_grid, &QListView::clicked, this, [this](const QModelIndex& index) {
        if (m_chooseOnClick) {
            chooseIndex(index);
        }
    });
    connect(m_grid, &QListView::doubleClicked, this, &LibraryView::chooseIndex);
    connect(m_grid->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this] { emit currentChanged(currentName()); });
    connect(m_grid, &QListView::customContextMenuRequested, this, &LibraryView::showMenu);
    connect(m_store, &LibraryStore::changed, this, &LibraryView::rebuild);
}

LibraryView::~LibraryView() {
    // ~QWidget deletes the model and the grid after this, with the connections to this view still
    // in place. The grid giving up the focus then disables the shared Favourites action, whose
    // changed signal would rebuild this half-destroyed view (its members gone, the model deleted):
    // an access violation when a popup was deleted with the focus still in its grid.
    if (m_favouriteAction != nullptr) {
        disconnect(m_favouriteAction, nullptr, this, nullptr);
    }
}

QSize LibraryView::tileSize() const {
    const QFontMetrics metrics = fontMetrics();
    return QSize(kPictureSize + 2 * kTilePadding,
                 kPictureSize + 2 * kTilePadding + kTextLines * metrics.lineSpacing());
}

void LibraryView::setItems(std::vector<LibraryItem> items) {
    m_items = std::move(items);
    QStringList names;
    for (const LibraryItem& item : m_items) {
        names << item.name;
    }
    m_store->prune(names); // an item deleted since stays in neither Favourites nor Recent
    rebuild();
}

void LibraryView::setInUse(const QString& name) {
    if (name == m_inUse && m_model->rowCount() > 0) {
        return;
    }
    m_inUse = name;
    rebuild();
}

void LibraryView::setFavouriteAction(QAction* action) {
    m_favouriteAction = action;
    m_favouriteKey = favouriteKeyText();
    if (action != nullptr) {
        // A remapped key in the tooltips. Only then: the action also changes when it is enabled or
        // disabled (as the focus enters or leaves a library), and a rebuild during a focus change
        // would pull the model from under the view.
        connect(action, &QAction::changed, this, [this] {
            if (const QString key = favouriteKeyText(); key != m_favouriteKey) {
                m_favouriteKey = key;
                rebuild();
            }
        });
    }
    rebuild();
}

void LibraryView::addBesideSearch(QWidget* widget) {
    QWidget* before = m_search;
    for (int i = m_searchRow->count() - 1; i >= 0; --i) {
        if (QWidget* w = m_searchRow->itemAt(i)->widget()) {
            before = w;
            break;
        }
    }
    m_searchRow->addWidget(widget);
    // Tab order as seen: the search box, the buttons beside it, the pictures.
    QWidget::setTabOrder(before, widget);
    QWidget::setTabOrder(widget, m_grid);
}

QString LibraryView::favouriteKeyText() const {
    return m_favouriteAction != nullptr ? m_favouriteAction->shortcut().toString(QKeySequence::NativeText)
                                        : QString();
}

void LibraryView::rebuild() {
    // The current tile is kept through the rebuild: the same item in the same group if it is
    // still there, else the same item, else the item in use.
    const QModelIndex before = m_grid->currentIndex();
    const bool hadTile = isTile(before);
    const QString keepName = hadTile ? before.data(kNameRole).toString() : m_inUse;
    const int keepSection = hadTile ? before.data(kSectionRole).toInt() : -1;

    const qreal scale = m_grid->devicePixelRatioF();
    const QColor ink = palette().color(QPalette::Text);
    const QSize tile = tileSize();
    const QString key = favouriteKeyText();
    const QString favouriteHint =
        key.isEmpty() ? tr("The right-click menu adds it to Favourites or takes it off")
                      //: %1 the key of Add to or Remove from Favourites, such as Ctrl+D
                      : tr("%1 or the right-click menu adds it to Favourites or takes it off").arg(key);

    const bool blocked = m_grid->selectionModel()->blockSignals(true);
    m_model->clear();
    const auto addHeading = [this](const QString& text) {
        auto* heading = new QStandardItem(text);
        QFont bold = font();
        bold.setBold(true);
        heading->setFont(bold);
        heading->setFlags(Qt::ItemIsEnabled); // not selectable: the arrows pass over it
        heading->setData(false, kTileRole);
        heading->setData(QVariant::fromValue(Qt::Alignment(Qt::AlignLeft | Qt::AlignVCenter)),
                         Qt::TextAlignmentRole);
        heading->setData(QFontMetrics(bold).horizontalAdvance(text) + 2 * kTilePadding, kHeadingWidthRole);
        //: a heading in a library's grid, such as "Favourites:"
        heading->setData(tr("%1:").arg(text), Qt::AccessibleTextRole);
        m_model->appendRow(heading);
    };
    const auto addTile = [&](const LibraryItem& item, Section section) {
        const bool favourite = m_store->isFavourite(item.name);
        const bool inUse = item.name == m_inUse;
        auto* entry = new QStandardItem(QIcon(tilePicture(item, favourite, inUse, scale, ink)), item.text);
        entry->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        entry->setData(item.name, kNameRole);
        entry->setData(true, kTileRole);
        entry->setData(static_cast<int>(section), kSectionRole);
        entry->setData(tile, Qt::SizeHintRole);
        QString accessible = item.text;
        if (favourite) {
            accessible += tr(", favourite");
        }
        if (inUse) {
            accessible += tr(", in use");
        }
        entry->setData(accessible, Qt::AccessibleTextRole);
        entry->setData(item.description, Qt::AccessibleDescriptionRole);
        const QString about = item.description.isEmpty() ? item.text : item.description;
        entry->setToolTip(item.name.isEmpty() ? about : about + QLatin1Char('\n') + favouriteHint);
        m_model->appendRow(entry);
    };
    const auto find = [this](const QString& name) -> const LibraryItem* {
        for (const LibraryItem& item : m_items) {
            if (item.name == name) {
                return &item;
            }
        }
        return nullptr;
    };

    const QStringList words = m_search->text().simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (!words.isEmpty()) {
        for (const LibraryItem& item : m_items) {
            bool all = true;
            for (const QString& word : words) {
                bool found = item.text.contains(word, Qt::CaseInsensitive) ||
                             item.name.contains(word, Qt::CaseInsensitive);
                for (const QString& tag : item.tags) {
                    found = found || tag.contains(word, Qt::CaseInsensitive);
                }
                all = all && found;
            }
            if (all) {
                addTile(item, Section::Search);
            }
        }
    } else {
        if (const LibraryItem* none = find(QString())) {
            addTile(*none, Section::None);
        }
        std::vector<const LibraryItem*> favourites;
        std::vector<const LibraryItem*> recent;
        for (const QString& name : m_store->favourites()) {
            if (const LibraryItem* item = find(name); item != nullptr && !name.isEmpty()) {
                favourites.push_back(item);
            }
        }
        for (const QString& name : m_store->recent()) {
            if (const LibraryItem* item = find(name); item != nullptr && !name.isEmpty()) {
                recent.push_back(item);
            }
        }
        if (!favourites.empty()) {
            addHeading(tr("Favourites"));
            for (const LibraryItem* item : favourites) {
                addTile(*item, Section::Favourites);
            }
        }
        if (!recent.empty()) {
            addHeading(tr("Recent"));
            for (const LibraryItem* item : recent) {
                addTile(*item, Section::Recent);
            }
        }
        if (!favourites.empty() || !recent.empty()) {
            addHeading(tr("All"));
        }
        for (const LibraryItem& item : m_items) {
            if (!item.name.isEmpty()) {
                addTile(item, Section::All);
            }
        }
    }

    QModelIndex keep;
    for (int pass = 0; pass < 2 && !keep.isValid(); ++pass) {
        for (int row = 0; row < m_model->rowCount(); ++row) {
            const QModelIndex index = m_model->index(row, 0);
            if (isTile(index) && index.data(kNameRole).toString() == keepName &&
                (pass == 1 || index.data(kSectionRole).toInt() == keepSection)) {
                keep = index;
                break;
            }
        }
    }
    if (keep.isValid()) {
        m_grid->selectionModel()->setCurrentIndex(keep, QItemSelectionModel::ClearAndSelect);
    }
    m_grid->selectionModel()->blockSignals(blocked);
    if (keep.isValid()) {
        m_grid->scrollTo(keep);
    }
    sizeHeadings();
    m_grid->viewport()->update();
    emit currentChanged(currentName());
}

QString LibraryView::currentName() const {
    const QModelIndex current = m_grid->currentIndex();
    return isTile(current) ? current.data(kNameRole).toString() : QString();
}

bool LibraryView::hasCurrent() const { return isTile(m_grid->currentIndex()); }

bool LibraryView::setCurrentName(const QString& name) {
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const QModelIndex index = m_model->index(row, 0);
        if (isTile(index) && index.data(kNameRole).toString() == name) {
            m_grid->selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect);
            m_grid->scrollTo(index);
            return true;
        }
    }
    return false;
}

void LibraryView::chooseIndex(const QModelIndex& index) {
    if (!isTile(index)) {
        return;
    }
    const QString name = index.data(kNameRole).toString();
    m_store->noteUsed(name); // Recent (not "None")
    emit chosen(name);
}

void LibraryView::toggleFavourite() {
    const QString name = currentName();
    if (hasCurrent() && !name.isEmpty()) {
        m_store->setFavourite(name, !m_store->isFavourite(name));
    }
}

void LibraryView::showMenu(const QPoint& at) {
    const QModelIndex under = m_grid->indexAt(at);
    if (isTile(under)) {
        m_grid->selectionModel()->setCurrentIndex(under, QItemSelectionModel::ClearAndSelect);
    }
    const QModelIndex current = m_grid->currentIndex();
    if (!isTile(current)) {
        return;
    }
    const QString name = current.data(kNameRole).toString();
    const QPersistentModelIndex currentTile(current); // a rebuild during the menu may drop the tile
    QMenu menu(this);
    QAction* choose = menu.addAction(tr("Choose"));
    QString text = m_store->isFavourite(name) ? tr("Remove from Favourites") : tr("Add to Favourites");
    if (const QString key = favouriteKeyText(); !key.isEmpty()) {
        text += QLatin1Char('\t') + key; // shown in the menu's key column
    }
    QAction* favourite = menu.addAction(text);
    favourite->setEnabled(!name.isEmpty());
    // From the keyboard (the Menu key), at the current tile rather than the pointer.
    const QPoint place = isTile(under) ? at : m_grid->visualRect(current).center();
    QAction* picked = menu.exec(m_grid->viewport()->mapToGlobal(place));
    if (picked == nullptr || !currentTile.isValid() || currentTile.data(kNameRole).toString() != name) {
        return; // the library changed under the menu: nothing is chosen
    }
    if (picked == choose) {
        chooseIndex(currentTile);
    } else if (picked == favourite) {
        toggleFavourite();
    }
}

QStringList LibraryView::shownNames() const {
    QStringList names;
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const QModelIndex index = m_model->index(row, 0);
        if (isTile(index)) {
            names << index.data(kNameRole).toString();
        }
    }
    return names;
}

std::vector<LibraryView::Section> LibraryView::shownSections() const {
    std::vector<Section> sections;
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const QModelIndex index = m_model->index(row, 0);
        if (isTile(index)) {
            sections.push_back(static_cast<Section>(index.data(kSectionRole).toInt()));
        }
    }
    return sections;
}

int LibraryView::tilesInView() const {
    const QRect view = m_grid->viewport()->rect();
    int count = 0;
    for (int row = 0; row < m_model->rowCount(); ++row) {
        const QModelIndex index = m_model->index(row, 0);
        count += isTile(index) && view.contains(m_grid->visualRect(index)) ? 1 : 0;
    }
    return count;
}

LibraryView* LibraryView::of(QWidget* widget) {
    for (QWidget* w = widget; w != nullptr; w = w->parentWidget()) {
        if (auto* view = qobject_cast<LibraryView*>(w)) {
            return view;
        }
    }
    return nullptr;
}

void LibraryView::sizeHeadings() {
    // Room for two rows of tiles or more (the popup, a tall tray): each heading on a line of its
    // own across the grid. One row (the tool tray's usual height): a heading is a narrow tile
    // before its group, so the group's pictures stay in view.
    const QSize tile = tileSize();
    const QWidget* viewport = m_grid->viewport();
    const int line = fontMetrics().lineSpacing() + 2 * kTilePadding;
    const bool lines = viewport->height() >= 2 * tile.height() + line;
    const int across = std::max(1, viewport->width() - 2 * m_grid->spacing() - 1);
    for (int row = 0; row < m_model->rowCount(); ++row) {
        QStandardItem* item = m_model->item(row);
        if (item->data(kTileRole).toBool()) {
            continue;
        }
        const QSize size =
            lines ? QSize(across, line) : QSize(item->data(kHeadingWidthRole).toInt(), tile.height());
        if (item->data(Qt::SizeHintRole).toSize() != size) {
            item->setData(size, Qt::SizeHintRole);
        }
    }
}

bool LibraryView::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize && watched == m_grid->viewport()) {
        sizeHeadings();
        return false;
    }
    if (event->type() != QEvent::KeyPress) {
        return QWidget::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
    if (key->key() == Qt::Key_Escape && !m_search->text().isEmpty()) {
        m_search->clear(); // Esc again (search empty) is the popup's: it closes
        return true;
    }
    if (watched == m_search && key->key() == Qt::Key_Down) {
        m_grid->setFocus(Qt::TabFocusReason);
        if (!hasCurrent()) {
            m_grid->setCurrentIndex(firstTileOf(m_model));
        }
        return true;
    }
    if (enter &&
        !(key->modifiers() &
          (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::ShiftModifier)) &&
        (watched == m_search || watched == m_grid)) {
        chooseIndex(m_grid->currentIndex());
        return true;
    }
    return QWidget::eventFilter(watched, event);
}

void LibraryView::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange ||
        event->type() == QEvent::FontChange || event->type() == QEvent::DevicePixelRatioChange) {
        rebuild(); // the "nothing" sign's colour, the tiles' size, the pictures' device pixels
    }
}

} // namespace cumadh::app
