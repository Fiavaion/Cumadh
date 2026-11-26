#pragma once

// Preferences > Hotkeys (MUDBOX_PARITY §1 and §8, PRD M1): every command with its
// shortcut, searchable, remappable, with conflicts flagged in words and an icon (not
// colour alone), and import/export as JSON. The navigation scheme's mouse bindings are
// listed at the end, read-only, and follow the scheme chosen on the Interface page.
//
// The page edits a copy of the hotkey map; the dialog applies it on OK.

#include "core/input/hotkey_map.h"
#include "core/input/navigation_scheme.h"

#include <QList>
#include <QWidget>

class QAction;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace cumadh::app {

class HotkeyPage final : public QWidget {
    Q_OBJECT

  public:
    HotkeyPage(const input::HotkeyMap& map, const QList<QAction*>& actions, QWidget* parent = nullptr);

    const input::HotkeyMap& map() const { return m_map; }
    bool hasConflicts() const { return !m_map.conflicts().empty(); }
    // Shows `scheme`'s mouse bindings in the read-only navigation rows.
    void setNavigationScheme(const input::NavigationScheme& scheme);
    // Imports the hotkeys in the file at path into the page's copy (Import..., and the smoke
    // check). True with report confirming how many shortcuts changed and any commands the file
    // names that this version lacks; false with report saying why nothing was imported.
    bool importFrom(const QString& path, QString& report);
    // Saves the page's hotkeys to the file at path (Export..., and the smoke check). True with
    // report confirming it, naming the file; false with report saying why it was not saved.
    bool exportTo(const QString& path, QString& report) const;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void rebuildRows();
    void refreshShortcuts();
    void applyFilter();
    void updateButtons();
    QString selectedId() const;
    QString nameOf(const QString& id) const;

    void changeSelected();
    void clearSelected();
    void resetSelected();
    void resetAll();
    void importFile();
    void exportFile();

    input::HotkeyMap m_map;
    QList<QAction*> m_actions;
    input::NavigationScheme m_scheme;

    QLineEdit* m_search = nullptr;
    QTableWidget* m_table = nullptr;
    QLabel* m_conflictSummary = nullptr;
    QPushButton* m_change = nullptr;
    QPushButton* m_clear = nullptr;
    QPushButton* m_reset = nullptr;
};

} // namespace cumadh::app
