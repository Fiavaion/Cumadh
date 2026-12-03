#pragma once

// The library view the Stamps, Stencils and Brush Presets panels and their popup choosers share
// (MUDBOX_PARITY §5 "Library panel of image alphas ...; user folders", "Library panel; one active
// stencil at a time"; PRD M3 brush presets; docs/design/ui-overhaul.md P4 and recommendations 2
// and 5: thumbnail grids with search, Favourites and Recent).
//
//   search box   filters by name and tags: every word typed must be found in the name or in one
//                of the tags, ignoring case. Down moves into the grid, Enter chooses the grid's
//                current item (the first match after typing), Esc clears the search (and, empty,
//                is left to the popup, which closes)
//   grid         a picture about 64 px square per item (device pixels follow the screen's scale)
//                with its name under it. Without a search: the "None" item (if the library has
//                one) first, then Favourites and Recent (the last six chosen, newest first), each
//                after a heading tile, then every item under "All"; a heading shows only when its
//                group has items (a line of its own where the grid has room for two rows of
//                tiles, else a narrow tile before its group). A star in the picture's corner marks a
//                favourite and a tick the item in use (shapes, not colours alone), and the accessible name
//                says both in words. Arrows move, Home and End go to the ends (headings are skipped), Enter
//                or a double click chooses, and a single click chooses where the panel asks for it (Stamps,
//                Stencils, the popups; not Brush Presets, whose Load button acts on the current item)
//   favourites   toggled by the right-click menu or by the hotkey system's Add to or Remove from
//                Favourites command (library.toggleFavourite, Ctrl+D by default, remappable),
//                which acts on the focused grid's current item; the item tooltips name its key
//
// Favourites and Recent are kept per library in preferences.ini (app_settings.h; Qt's test
// location in scripted runs) under "<key>/favourites" and "<key>/recent", by item name, by a
// LibraryStore that the panel and its popup share. Every item view uses ItemDelegate's selection
// and focus frame (item_delegate.h).

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <vector>

class QAction;
class QHBoxLayout;
class QLineEdit;
class QListView;
class QStandardItemModel;

namespace cumadh::app {

struct LibraryItem {
    QString name;        // what is chosen; empty for the "None" item
    QString text;        // shown under the picture: the name, or "Name (yours)"
    QString description; // tooltip and accessible description
    QStringList tags;    // searched with the name
    QImage picture;      // any size, square; null draws a "nothing" sign
};

class LibraryStore final : public QObject {
    Q_OBJECT

  public:
    static constexpr int kRecentCount = 6;

    // `key`: the preferences group, such as "library/stamps".
    LibraryStore(QString key, QObject* parent);

    const QString& key() const { return m_key; }
    const QStringList& favourites() const { return m_favourites; }
    const QStringList& recent() const { return m_recent; } // newest first
    bool isFavourite(const QString& name) const { return m_favourites.contains(name); }
    void setFavourite(const QString& name, bool favourite);
    // `name` to the front of Recent (at most kRecentCount kept).
    void noteUsed(const QString& name);
    // Drops the names that are not in `existing` from both lists (an item deleted since).
    void prune(const QStringList& existing);
    // Reads both lists from preferences.ini again.
    void reload();

  signals:
    void changed();

  private:
    void save() const;

    QString m_key;
    QStringList m_favourites;
    QStringList m_recent;
};

class LibraryView final : public QWidget {
    Q_OBJECT

  public:
    enum class Section { None, Favourites, Recent, All, Search };

    LibraryView(LibraryStore* store, const QString& accessibleName, QWidget* parent);
    ~LibraryView() override;

    // The library's items, "None" (an empty name) first if it has one.
    void setItems(std::vector<LibraryItem> items);
    const std::vector<LibraryItem>& items() const { return m_items; }
    LibraryStore* store() const { return m_store; }

    // Marks `name` with the tick (empty: "None").
    void setInUse(const QString& name);
    const QString& inUse() const { return m_inUse; }
    // The grid's current item (empty for "None" or no item; see hasCurrent).
    QString currentName() const;
    bool hasCurrent() const;
    // Makes the first tile of `name` current and scrolls to it. False if it is not shown.
    bool setCurrentName(const QString& name);

    void setChooseOnClick(bool choose) { m_chooseOnClick = choose; }
    // The Add to or Remove from Favourites command, whose key the tooltips and menu name.
    void setFavouriteAction(QAction* action);
    QAction* favouriteAction() const { return m_favouriteAction; }
    // Toggles the current item's favourite (not "None").
    void toggleFavourite();
    // Places `widget` (Add Images…) beside the search box.
    void addBesideSearch(QWidget* widget);

    QLineEdit* searchBox() const { return m_search; }
    QListView* grid() const { return m_grid; }
    // The items the grid shows now, in order, without headings: their names, and their sections.
    QStringList shownNames() const;
    std::vector<Section> shownSections() const;
    // Item tiles (not headings) wholly inside the grid's viewport.
    int tilesInView() const;
    // The size of one item tile, in logical pixels.
    QSize tileSize() const;

    // The LibraryView `widget` is in, or null.
    static LibraryView* of(QWidget* widget);

    static constexpr int kPictureSize = 64; // logical pixels

  signals:
    void chosen(const QString& name);
    void currentChanged(const QString& name);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

  private:
    void rebuild();
    void sizeHeadings();
    void chooseIndex(const QModelIndex& index);
    void showMenu(const QPoint& at);
    QString favouriteKeyText() const;

    LibraryStore* m_store;
    QString m_accessibleName;
    std::vector<LibraryItem> m_items;
    QString m_inUse;
    bool m_chooseOnClick = false;
    QPointer<QAction> m_favouriteAction;
    QString m_favouriteKey; // its key as the tooltips show it
    QHBoxLayout* m_searchRow = nullptr;
    QLineEdit* m_search = nullptr;
    QListView* m_grid = nullptr;
    QStandardItemModel* m_model = nullptr;
};

} // namespace cumadh::app
