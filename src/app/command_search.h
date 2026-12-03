#pragma once

// Find Command (docs/design/ui-overhaul.md option A and recommendation 4, problem P9 "no way to find
// a command or brush by name"; owner decision 2026-12-03: F3, remappable): a popup over the top
// centre of the window with a search box and a list of what matches. Help > Find Command opens it
// (MainWindow, main_window_quick.cpp), which gives it the entries:
//
//   commands   every command in the hotkey table, with its menu path ("Windows > Layout") and its
//              key as the hotkey map has it now (so a remapped key shows); the sculpt and paint
//              brushes are commands too, shown as "Sculpt brush" or "Paint brush" (choosing one
//              selects it, leaving or entering paint mode as its command does), and so are the
//              panels (the Windows menu's commands show them)
//   items      every stamp, stencil and brush preset in the libraries (choosing a stamp or a
//              preset gives it to the active brush, a stencil becomes the stencil)
//
// Search: the words typed, in any order and any case, must each appear in the entry's name, its
// menu path or kind, or its tags; mnemonic ampersands and ellipses are not part of the text.
// Ranking (rankEntries): entries whose name has every word at the start of one of its words
// first, then those whose name contains every word, then those matched through the path, kind or
// tags; within each, commands before items, an exact name first, shorter names first, then the
// order given. At most kMaxResults are shown.
//
// Keyboard: the focus is in the search box; Up and Down (and Page Up, Page Down) move through the
// results, Enter runs the current one, Esc closes; Tab reaches the list. A command that cannot run
// now is listed greyed, says "Unavailable now" in words (not by colour alone) with what it does in
// its tooltip and description, and Enter on it does nothing. Each row shows the name, the path or
// kind, and the key right-aligned; its accessible name says all three. Running an entry, Esc or a
// click outside closes the popup and the focus goes back to where it was.

#include <QFrame>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QLabel;
class QLineEdit;
class QTreeWidget;

namespace cumadh::app {

struct SearchEntry {
    enum class Kind { Command, Item };
    Kind kind = Kind::Command;
    QString id;            // the command's id, or "<kind>:<name>" for an item (for checks)
    QString name;          // shown and searched ("Reset Layout")
    QString where;         // the menu path or kind ("Windows > Layout", "Stamp")
    QString shortcut;      // the key in native text, or empty
    QString description;   // the tooltip: what it does
    QStringList keywords;  // searched too (a library item's tags)
    bool available = true; // false: listed greyed, and Enter does nothing
    std::function<void()> run;
};

// The indexes of `entries` that match `query`, best first (see above), at most `limit`. An empty
// query matches everything, in the order given.
std::vector<int> rankEntries(const std::vector<SearchEntry>& entries, const QString& query, int limit);

class CommandSearch final : public QFrame {
    Q_OBJECT

  public:
    static constexpr int kMaxResults = 50;

    // A popup window of `parent`, deleted on close; `returnFocusTo` gets the focus back.
    CommandSearch(std::vector<SearchEntry> entries, QWidget* returnFocusTo, QWidget* parent);

    // Shows it over the top centre of `windowArea` (global coordinates) and focuses the search box.
    void openOver(const QRect& windowArea);

    QLineEdit* searchBox() const { return m_search; }
    QTreeWidget* results() const { return m_results; }
    // The entries shown, in order, and the current one (null when none).
    std::vector<const SearchEntry*> shownEntries() const;
    const SearchEntry* currentEntry() const;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    void refresh();
    // Runs the current entry if it is available: closes the popup first, so the focus is back.
    void runCurrent();

    std::vector<SearchEntry> m_entries;
    std::vector<int> m_shown;
    QPointer<QWidget> m_returnFocusTo;
    QLineEdit* m_search = nullptr;
    QTreeWidget* m_results = nullptr;
    QLabel* m_count = nullptr;
};

} // namespace cumadh::app
