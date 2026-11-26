#pragma once

// The user guide window (Help > User Guide, Help > Hotkeys; ADR-030): the Markdown pages of
// docs/user shown with Qt's own Markdown rendering (QTextBrowser), with Back, Forward and
// Contents buttons. Links between pages open in the window; web links open in the browser.
//
// A separate, non-modal window, so the guide can sit beside the viewport while the user
// follows it. Keyboard: Tab reaches the buttons and the page; in the page, Tab moves
// between links and Enter follows one; Alt+Left and Alt+Right go back and forward
// (QTextBrowser's own keys); Escape closes the window.

#include <QString>
#include <QWidget>

class QPushButton;
class QTextBrowser;

namespace cumadh::app {

class HelpBrowser final : public QWidget {
    Q_OBJECT

  public:
    // `docsDirectory`: the folder holding index.md (docs_locator.h).
    explicit HelpBrowser(QString docsDirectory, QWidget* parent = nullptr);

    // Shows `page` (a file name in the docs folder, e.g. "hotkeys.md") and brings the
    // window to the front. A missing page shows a short explanation instead.
    void showPage(const QString& page);

    // The page shown, relative to the docs folder ("index.md"), or empty if none.
    QString currentPage() const;
    // Whether the last page asked for was found.
    bool pageFound() const { return m_found; }
    const QString& docsDirectory() const { return m_docsDirectory; }
    QTextBrowser* browser() const { return m_browser; }

  protected:
    void keyPressEvent(QKeyEvent* event) override;

  private:
    void updateTitle();

    QString m_docsDirectory;
    QTextBrowser* m_browser;
    QPushButton* m_back;
    QPushButton* m_forward;
    QPushButton* m_contents;
    bool m_found = false;
};

} // namespace cumadh::app
