// MainWindow's Help menu (MUDBOX_PARITY §1 menus "... Windows, Help"; PRD M6 "User docs,
// first-run tutorial scene"; ADR-030): the user guide, the hotkey cheat sheet and the tutorial.
// Each command is a QAction registered with the hotkey system, so every key is remappable.

#include "app/help/docs_locator.h"
#include "app/help/help_browser.h"
#include "app/help/tutorial_controller.h"
#include "app/help/tutorial_dock.h"
#include "app/main_window.h"

#include <QAction>
#include <QMenu>
#include <QMenuBar>

namespace cumadh::app {

void MainWindow::createHelpMenu() {
    // No mnemonic, as for Paint: every letter of "Help" is taken at the window's level (Edit, String
    // length, Clear, Preset; LESSON-UI-008). Alt or F10 and the arrows reach it, and F1 opens the guide.
    QMenu* helpMenu = menuBar()->addMenu(tr("Help"));
    // F1 is the platforms' help key; nothing else in Cumadh uses it.
    QAction* guide = addCommand(helpMenu, QStringLiteral("help.userGuide"), tr("&User Guide"),
                                QStringLiteral("F1"), tr("Open Cumadh's user guide"));
    QAction* keys = addCommand(helpMenu, QStringLiteral("help.hotkeys"), tr("&Hotkeys"), QString(),
                               tr("List every default key and where it matches Mudbox"));
    createFindCommand(helpMenu); // F3, main_window_quick.cpp
    helpMenu->addSeparator();
    QAction* tutorial = addCommand(helpMenu, QStringLiteral("help.startTutorial"), tr("Start &Tutorial"),
                                   QString(), tr("Open the tutorial scene and its step-by-step panel"));
    connect(guide, &QAction::triggered, this, [this] { showHelp(QLatin1String(kGuideIndexPage)); });
    connect(keys, &QAction::triggered, this, [this] { showHelp(QLatin1String(kHotkeysPage)); });

    m_tutorial = new TutorialController(this);
    connect(tutorial, &QAction::triggered, m_tutorial, &TutorialController::start);
    connect(m_tutorial->dock(), &TutorialDock::userGuideRequested, this,
            [this] { showHelp(QLatin1String(kGuideIndexPage)); });
}

void MainWindow::showHelp(const QString& page) {
    if (m_helpBrowser == nullptr) {
        m_helpBrowser = new HelpBrowser(defaultDocsDirectory(), this);
    }
    m_helpBrowser->showPage(page);
}

} // namespace cumadh::app
