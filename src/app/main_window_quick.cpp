// The main window's quick popup and Find Command (docs/design/ui-overhaul.md option A,
// recommendation 4, problem P9; owner decision 2026-12-03): Sculpt > Quick Brush Settings
// (Shift+Space) opens the active brush's essentials at the pointer (quick_popup.h), and Help > Find
// Command (F3) searches every command, brush, stamp, stencil, preset and panel (command_search.h).
// Both are commands registered with the hotkey system, so their keys are remappable in Preferences
// and listed on the hotkeys page.

#include "app/command_search.h"
#include "app/dock_panels.h"
#include "app/help/hotkey_sheet.h"
#include "app/hotkeys.h"
#include "app/library_view.h"
#include "app/main_window.h"
#include "app/preset_dock.h"
#include "app/properties_dock.h"
#include "app/quick_popup.h"
#include "app/stamp_dock.h"
#include "app/stencil_dock.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"

#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QMenu>
#include <QMenuBar>
#include <QStatusBar>
#include <QToolButton>

namespace cumadh::app {

QuickPopup* MainWindow::quickPopup() const { return m_quickPopup; }

CommandSearch* MainWindow::commandSearch() const { return m_commandSearch; }

QAction* MainWindow::createQuickPopupCommand(QMenu* sculptMenu) {
    // Beside §8 B / M, which it complements: like them it acts on the brush the next stroke uses,
    // the paint brush in paint mode, so one command serves both modes.
    m_quickPopupAction = addCommand(sculptMenu, QStringLiteral("brush.quickPopup"),
                                    tr("&Quick Brush Settings"), QStringLiteral("Shift+Space"),
                                    tr("Show the brush's size, strength, falloff and stamp at the pointer"));
    m_quickPopupAction->setAutoRepeat(false); // a held key does not open and close it in turn
    connect(m_quickPopupAction, &QAction::triggered, this, &MainWindow::openQuickPopup);
    return m_quickPopupAction;
}

QAction* MainWindow::createFindCommand(QMenu* helpMenu) {
    // F3: Blender's search key; free in Cumadh's table and in every navigation scheme (they bind
    // only mouse buttons with modifiers).
    m_findCommandAction =
        addCommand(helpMenu, QStringLiteral("help.findCommand"), tr("&Find Command…"), QStringLiteral("F3"),
                   tr("Type to find any command, brush, stamp, stencil, preset or panel"));
    m_findCommandAction->setAutoRepeat(false);
    connect(m_findCommandAction, &QAction::triggered, this, &MainWindow::openCommandSearch);
    return m_findCommandAction;
}

QWidget* MainWindow::focusToReturnTo() const {
    QWidget* focus = QApplication::focusWidget();
    if (focus == nullptr || focus->window() != this || QGuiApplication::focusWindow() == m_viewport) {
        return centralWidget(); // the viewport's container, which hands the focus to the viewport
    }
    return focus;
}

void MainWindow::openQuickPopup() {
    if (m_quickPopup != nullptr) {
        m_quickPopup->close(); // its own key closes it (the popup sees the key first, normally)
        return;
    }
    // Never in the middle of a stroke: the popup would take the pointer from it. The command is
    // refused, with a word why, rather than queued until the stroke ends.
    if (m_strokes->strokeInProgress()) {
        statusBar()->showMessage(tr("Quick Brush Settings: finish the stroke first, then press %1 again.")
                                     .arg(m_quickPopupAction->shortcut().toString(QKeySequence::NativeText)),
                                 5'000);
        return;
    }
    QWidget* view = centralWidget();
    const QRect viewArea(view->mapToGlobal(QPoint(0, 0)), view->size());
    const QPoint pointer = QCursor::pos();
    const bool atPointer = viewArea.contains(pointer);
    auto* popup = new QuickPopup(m_strokes, m_paint, m_stamps, m_quickPopupAction, focusToReturnTo(), this);
    m_quickPopup = popup;
    // §5: the stamp library on top of the quick popup, at its Stamp button; a choice returns there.
    connect(popup, &QuickPopup::chooseStampRequested, this,
            [this, popup] { chooseAlpha(sculpt::AlphaKind::Stamp, popup->stampButton()); });
    // §4: the curve editor is the Properties panel's Falloff section.
    connect(popup, &QuickPopup::editFalloffRequested, this, [this] {
        showPanel(m_propertiesDock);
        m_propertiesDock->focusSection(PropertiesDock::Section::Falloff);
    });
    popup->openAt(atPointer ? pointer : viewArea.center(), !atPointer);
}

namespace {

QString shortcutText(const QAction* action) { return action->shortcut().toString(QKeySequence::NativeText); }

// A library's items (not "None") as Find Command entries of `kind` that `choose` applies.
void addLibraryEntries(std::vector<SearchEntry>& entries, const LibraryView& library, const QString& idPrefix,
                       const QString& kind, const std::function<void(const QString&)>& choose) {
    for (const LibraryItem& item : library.items()) {
        if (item.name.isEmpty()) {
            continue;
        }
        SearchEntry entry;
        entry.kind = SearchEntry::Kind::Item;
        entry.id = idPrefix + item.name;
        entry.name = item.text;
        entry.where = kind;
        entry.description = item.description;
        entry.keywords = item.tags;
        entry.run = [choose, name = item.name] { choose(name); };
        entries.push_back(std::move(entry));
    }
}

} // namespace

void MainWindow::openCommandSearch() {
    if (m_commandSearch != nullptr) {
        m_commandSearch->close();
        return;
    }
    if (m_strokes->strokeInProgress()) { // as for the quick popup: never take the pointer from a stroke
        statusBar()->showMessage(tr("Find Command: finish the stroke first, then press %1 again.")
                                     .arg(shortcutText(m_findCommandAction)),
                                 5'000);
        return;
    }
    std::vector<SearchEntry> entries;
    // Every command, with its menu path and its key as the hotkey map has it now.
    for (QAction* action : m_hotkeys->actions()) {
        if (action == m_findCommandAction) {
            continue;
        }
        SearchEntry entry;
        entry.id = action->objectName();
        entry.name = HotkeyManager::displayName(action);
        const QStringList path = menuPathOf(action);
        if (entry.id.startsWith(QLatin1String("brush.")) && action->actionGroup() != nullptr) {
            entry.where = tr("Sculpt brush"); // the Sculpt menu's brushes (MUDBOX_PARITY §3)
        } else if (entry.id.startsWith(QLatin1String("paintBrush."))) {
            entry.where = tr("Paint brush"); // the Paint menu's brushes (§9)
        } else {
            entry.where = path.isEmpty() ? tr("Command") : path.join(QStringLiteral(" > "));
        }
        entry.keywords = path;
        entry.shortcut = shortcutText(action);
        entry.description = action->statusTip();
        entry.available = action->isEnabled();
        entry.run = [action = QPointer<QAction>(action)] {
            if (action != nullptr) {
                action->trigger();
            }
        };
        entries.push_back(std::move(entry));
    }
    // The libraries' items (MUDBOX_PARITY §5, PRD M3 brush presets).
    addLibraryEntries(entries, *m_stampDock->library(), QStringLiteral("stamp:"), tr("Stamp"),
                      [this](const QString& name) { m_stampDock->choose(name); });
    addLibraryEntries(entries, *m_stencilDock->library(), QStringLiteral("stencil:"), tr("Stencil"),
                      [this](const QString& name) { m_stencilDock->choose(name); });
    addLibraryEntries(entries, *m_presetDock->library(), QStringLiteral("preset:"), tr("Brush preset"),
                      [this](const QString& name) { m_presetDock->load(name); });

    auto* search = new CommandSearch(std::move(entries), focusToReturnTo(), this);
    m_commandSearch = search;
    const int top = menuBar()->isVisible() ? menuBar()->height() : 0;
    search->openOver(QRect(mapToGlobal(QPoint(0, top)), QSize(width(), height() - top)));
}

} // namespace cumadh::app
