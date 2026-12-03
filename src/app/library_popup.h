#pragma once

// A library as a popup at the button that asked for it (docs/design/ui-overhaul.md option A: "The
// thumbnail buttons open the same library as a popup at the button"; MUDBOX_PARITY §5 library
// panels): the Properties panel's Stamp, Stencil and Brush preset buttons open it.
//
// It shows a LibraryView (library_view.h) with the same items, Favourites and Recent as the tool
// tray's panel (one LibraryStore for both), the keyboard focus on the item in use, and a "Show in
// Tray" button that opens the full panel instead. A choice (a click, or Enter) closes it; so do
// Esc (after clearing a search) and a click outside it. When it closes the focus goes back to the
// button that opened it. It opens below the button, or above it where the screen has no room
// below, and is kept inside the screen's available area.

#include <QFrame>
#include <QPointer>

class QAction;
class QPushButton;

namespace cumadh::app {

class LibraryView;

class LibraryPopup final : public QFrame {
    Q_OBJECT

  public:
    // A popup of `source`'s items and store; `title` heads it ("Choose a stamp").
    LibraryPopup(const LibraryView& source, const QString& title, QWidget* anchor);

    LibraryView* library() const { return m_library; }
    QPushButton* showInTrayButton() const { return m_showInTray; }

    // Places the popup at the anchor, shows it and focuses the item in use.
    void open();

  signals:
    void chosen(const QString& name);
    void showInTrayRequested();

  protected:
    void keyPressEvent(QKeyEvent* event) override;
    void hideEvent(QHideEvent* event) override;

  private:
    QPointer<QWidget> m_anchor;
    LibraryView* m_library = nullptr;
    QPushButton* m_showInTray = nullptr;
};

} // namespace cumadh::app
