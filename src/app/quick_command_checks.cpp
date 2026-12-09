#include "app/quick_command_checks.h"

#include "app/command_search.h"
#include "app/dock_panels.h"
#include "app/help/hotkey_sheet.h"
#include "app/hotkey_focus_checks.h"
#include "app/hotkeys.h"
#include "app/library_view.h"
#include "app/main_window.h"
#include "app/properties/brush_section.h"
#include "app/properties/collapsible_section.h"
#include "app/properties_dock.h"
#include "app/quick_popup.h"
#include "app/smoke_ui_checks.h"
#include "app/stamp_dock.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "sculpt/ops/brush_op.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCursor>
#include <QDir>
#include <QDockWidget>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QScreen>
#include <QSpinBox>
#include <QToolButton>
#include <QTreeWidget>
#include <QWindow>

#include <qpa/qwindowsysteminterface.h>

namespace cumadh::app {
namespace {

void settle() {
    for (int i = 0; i < 5; ++i) {
        QApplication::processEvents();
    }
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // closed popups are gone
    QApplication::processEvents();
}

void sendKey(QWidget* target, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
             const QString& text = QString()) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers, text);
    QCoreApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers, text);
    QCoreApplication::sendEvent(target, &release);
}

// Types `text` into `box` a key at a time, as a user does.
void typeInto(QWidget* box, const QString& text) {
    for (const QChar c : text) {
        const int key = c == QLatin1Char(' ') ? Qt::Key_Space : QChar(c.toUpper()).unicode();
        sendKey(box, key, Qt::NoModifier, QString(c));
    }
    settle();
}

// Gives the viewport the keyboard focus as a click into it would (scripted runs need not have the
// system's focus).
void focusViewport(MainWindow* window) {
    QWindowSystemInterface::handleFocusWindowChanged(window->windowHandle(), Qt::ActiveWindowFocusReason);
    QWindowSystemInterface::flushWindowSystemEvents();
    window->centralWidget()->setFocus(Qt::OtherFocusReason);
    QWindowSystemInterface::handleFocusWindowChanged(window->viewport(), Qt::ActiveWindowFocusReason);
    QWindowSystemInterface::flushWindowSystemEvents();
    settle();
}

bool viewportFocused(MainWindow* window) {
    return QApplication::focusWidget() == window->centralWidget() ||
           QGuiApplication::focusWindow() == window->viewport();
}

QString focusText() {
    const QWidget* focus = QApplication::focusWidget();
    return focus == nullptr ? QStringLiteral("nothing")
                            : QString::fromLatin1(focus->metaObject()->className());
}

QSpinBox* propertiesSizeBox(MainWindow* window) {
    for (QSpinBox* box : window->propertiesDock()->brush()->findChildren<QSpinBox*>()) {
        if (box->accessibleName() == BrushSection::tr("Brush size in screen pixels")) {
            return box;
        }
    }
    return nullptr;
}

void saveScreen(MainWindow* window, const QRect& around, const QString& path) {
    if (QScreen* screen = window->screen()) {
        const QRect area = around.adjusted(-40, -40, 40, 40).intersected(screen->geometry());
        screen
            ->grabWindow(0, area.x() - screen->geometry().x(), area.y() - screen->geometry().y(),
                         area.width(), area.height())
            .save(path);
    }
}

// With the keyboard focus on `widget`, Shift+Space (through the platform key path) opens the quick
// popup and does not press the widget as plain Space would.
void checkShiftSpaceOnFocused(MainWindow* window, QWidget* widget, const QString& what,
                              QStringList& failures) {
    if (window->quickPopup() != nullptr) {
        window->quickPopup()->close();
        settle();
    }
    QWindowSystemInterface::handleFocusWindowChanged(window->windowHandle(), Qt::ActiveWindowFocusReason);
    QWindowSystemInterface::flushWindowSystemEvents();
    widget->setFocus(Qt::OtherFocusReason);
    settle();
    if (QApplication::focusWidget() != widget || QGuiApplication::focusWindow() == nullptr) {
        failures << QStringLiteral("quick popup: could not focus %1").arg(what);
        return;
    }
    int presses = 0;
    QMetaObject::Connection counting;
    if (auto* button = qobject_cast<QAbstractButton*>(widget)) {
        counting = QObject::connect(button, &QAbstractButton::pressed, [&presses] { ++presses; });
    }
    pressLikeUser(Qt::Key_Space, QStringLiteral(" "), Qt::ShiftModifier);
    settle();
    QObject::disconnect(counting);
    if (window->quickPopup() == nullptr) {
        failures << QStringLiteral("quick popup: Shift+Space with the focus on %1 did not open it").arg(what);
    } else {
        window->quickPopup()->close();
        settle();
    }
    if (presses != 0) {
        failures << QStringLiteral("quick popup: Shift+Space pressed %1").arg(what);
    }
}

void checkShiftSpaceKept(MainWindow* window, QStringList& failures) {
    if (QToolButton* tile = trayButton(window, QStringLiteral("brush.sculpt"))) {
        checkShiftSpaceOnFocused(window, tile, QStringLiteral("a tool tile"), failures);
    } else {
        failures << QStringLiteral("quick popup: no Sculpt tray tile to focus");
    }
    showPanel(window->stampDock());
    settle();
    checkShiftSpaceOnFocused(window, window->stampDock()->library()->grid(),
                             QStringLiteral("the library grid"), failures);
    if (auto* sculptTools = window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"))) {
        showPanel(sculptTools);
    }
}

void checkQuickPopup(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                     QStringList& failures) {
    QAction* open = window->hotkeys()->action(QStringLiteral("brush.quickPopup"));
    QAction* ortho = window->hotkeys()->action(QStringLiteral("view.orthographic"));
    if (open == nullptr || ortho == nullptr) {
        failures << QStringLiteral("quick popup: no brush.quickPopup or view.orthographic command");
        return;
    }
    if (open->shortcut() != QKeySequence(QStringLiteral("Shift+Space"))) {
        failures << QStringLiteral("quick popup: its key is %1, not Shift+Space")
                        .arg(open->shortcut().toString(QKeySequence::PortableText));
    }
    if (menuPathOf(open) != QStringList{QStringLiteral("Sculpt")}) {
        failures << QStringLiteral("quick popup: its command is not in the Sculpt menu");
    }
    StrokeController* strokes = window->strokes();
    const float sizeBefore = strokes->activePreset().size;

    // Its command opens it, the focus on Size.
    focusViewport(window);
    open->trigger();
    settle();
    QuickPopup* popup = window->quickPopup();
    if (popup == nullptr || !popup->isVisible()) {
        failures << QStringLiteral("quick popup: its command did not open it");
        return;
    }
    if (QApplication::focusWidget() != popup->sizeBox()) {
        failures << QStringLiteral("quick popup: the focus starts on %1, not the Size box").arg(focusText());
    }
    for (const QString& clash : duplicateMnemonics(popup)) {
        failures << QStringLiteral("quick popup mnemonic clash %1").arg(clash);
    }
    // Size in step with the Properties panel and the brush, both ways.
    QSpinBox* properties = propertiesSizeBox(window);
    popup->sizeBox()->setValue(61);
    settle();
    if (strokes->activePreset().size != 61.0f || properties == nullptr || properties->value() != 61) {
        failures << QStringLiteral("quick popup: Size 61 there gave the brush %1 and Properties %2")
                        .arg(strokes->activePreset().size)
                        .arg(properties != nullptr ? properties->value() : -1);
    }
    if (properties != nullptr) {
        properties->setValue(47);
        settle();
        if (popup->sizeBox()->value() != 47 || popup->sizeSlider()->value() != 47) {
            failures << QStringLiteral("quick popup: Size 47 in Properties shows %1 / %2 in the popup")
                            .arg(popup->sizeBox()->value())
                            .arg(popup->sizeSlider()->value());
        }
    }
    strokes->setSize(52);
    settle();
    if (popup->sizeBox()->value() != 52) {
        failures
            << QStringLiteral("quick popup: the brush's size 52 shows as %1").arg(popup->sizeBox()->value());
    }
    // Esc closes it; the focus is back in the viewport.
    sendKey(popup->sizeBox(), Qt::Key_Escape);
    settle();
    if (window->quickPopup() != nullptr) {
        failures << QStringLiteral("quick popup: Esc did not close it");
    } else if (!viewportFocused(window)) {
        failures
            << QStringLiteral("quick popup: after Esc the focus is on %1, not the viewport").arg(focusText());
    }

    // Shift+Space typed into the viewport opens it through the hotkey map, without Space's
    // Orthographic toggle.
    focusViewport(window);
    int orthoToggles = 0;
    const QMetaObject::Connection counting =
        QObject::connect(ortho, &QAction::triggered, [&orthoToggles] { ++orthoToggles; });
    const ProjectionMode projection = window->viewport()->camera().projection;
    const bool viaViewport = QGuiApplication::focusWindow() == window->viewport();
    pressLikeUser(Qt::Key_Space, QStringLiteral(" "), Qt::ShiftModifier);
    settle();
    popup = window->quickPopup();
    if (popup == nullptr) {
        failures << QStringLiteral(
                        "quick popup: Shift+Space typed into the viewport (focus window %1) did not "
                        "open it")
                        .arg(viaViewport ? QStringLiteral("the viewport")
                                         : QStringLiteral("not the viewport"));
    }
    if (orthoToggles != 0 || window->viewport()->camera().projection != projection) {
        failures << QStringLiteral("quick popup: Shift+Space also toggled Orthographic (Space)");
    }
    QObject::disconnect(counting);
    if (popup != nullptr) {
        const QRect view(window->centralWidget()->mapToGlobal(QPoint(0, 0)), window->centralWidget()->size());
        const QPoint pointer = QCursor::pos();
        const QRect placed = popup->frameGeometry();
        const bool atPointer = view.contains(pointer);
        const QScreen* screen = popup->screen();
        if (screen != nullptr && !screen->availableGeometry().contains(placed)) {
            failures << QStringLiteral("quick popup: not wholly on screen");
        }
        if (!atPointer && (placed.center() - view.center()).manhattanLength() > 4 && screen != nullptr &&
            screen->availableGeometry().contains(view)) {
            failures << QStringLiteral(
                "quick popup: with the pointer outside the viewport it is not centred on it");
        }
        notes << QStringLiteral("quick popup: opened %1 by Shift+Space typed into %2")
                     .arg(atPointer ? QStringLiteral("at the pointer")
                                    : QStringLiteral("centred on the viewport"),
                          viaViewport ? QStringLiteral("the viewport window")
                                      : QStringLiteral("the main window"));
        if (!outputDirectory.isEmpty()) {
            const QDir out(outputDirectory);
            popup->grab().save(out.filePath(QStringLiteral("quick_popup.png")));
            saveScreen(window, placed.united(view.intersected(placed.adjusted(-200, -150, 200, 150))),
                       out.filePath(QStringLiteral("quick_popup_screen.png")));
        }
        // Its own key again closes it, from the Size box that would type the Space.
        pressLikeUser(Qt::Key_Space, QStringLiteral(" "), Qt::ShiftModifier);
        settle();
        if (window->quickPopup() != nullptr) {
            sendKey(popup->sizeBox(), Qt::Key_Space, Qt::ShiftModifier, QStringLiteral(" "));
            settle();
            failures << QStringLiteral("quick popup: Shift+Space in it %1")
                            .arg(window->quickPopup() == nullptr
                                     ? QStringLiteral(
                                           "closed it only when sent to the Size box itself (the key "
                                           "did not reach the popup)")
                                     : QStringLiteral("did not close it"));
        }
        if (window->quickPopup() != nullptr) {
            window->quickPopup()->close();
            settle();
        }
        if (!viewportFocused(window)) {
            failures << QStringLiteral("quick popup: after closing it the focus is on %1, not the viewport")
                            .arg(focusText());
        }
    }
    strokes->setSize(sizeBefore);
    checkShiftSpaceKept(window, failures);
}

// The current result after typing `query` into a fresh Find Command popup (null popup on failure).
CommandSearch* openSearch(MainWindow* window, const QString& query) {
    QAction* find = window->hotkeys()->action(QStringLiteral("help.findCommand"));
    find->trigger();
    settle();
    CommandSearch* search = window->commandSearch();
    if (search != nullptr) {
        typeInto(search->searchBox(), query);
    }
    return search;
}

void checkFindCommand(MainWindow* window, const QString& outputDirectory, QStringList& notes,
                      QStringList& failures) {
    HotkeyManager* hotkeys = window->hotkeys();
    QAction* find = hotkeys->action(QStringLiteral("help.findCommand"));
    QAction* reset = hotkeys->action(QStringLiteral("window.resetLayout"));
    if (find == nullptr || reset == nullptr) {
        failures << QStringLiteral("Find Command: no help.findCommand or window.resetLayout command");
        return;
    }
    if (find->shortcut() != QKeySequence(Qt::Key_F3) ||
        menuPathOf(find) != QStringList{QStringLiteral("Help")}) {
        failures << QStringLiteral("Find Command: not in the Help menu with F3");
    }
    // A remapped key shows in the list.
    const input::HotkeyMap saved = hotkeys->map();
    input::HotkeyMap remapped = saved;
    remapped.setShortcut("window.resetLayout", "Ctrl+Alt+Shift+L");
    hotkeys->setMap(remapped);
    const QString resetKey = reset->shortcut().toString(QKeySequence::NativeText);

    focusViewport(window);
    CommandSearch* search = openSearch(window, QStringLiteral("reset lay"));
    if (search == nullptr) {
        failures << QStringLiteral("Find Command: its command did not open it");
        hotkeys->setMap(saved);
        return;
    }
    if (QApplication::focusWidget() != search->searchBox()) {
        failures << QStringLiteral("Find Command: the focus is on %1, not the search box").arg(focusText());
    }
    const std::vector<const SearchEntry*> shown = search->shownEntries();
    QTreeWidgetItem* first = search->results()->topLevelItem(0);
    if (shown.empty() || shown.front()->id != QStringLiteral("window.resetLayout") || first == nullptr) {
        failures << QStringLiteral("Find Command: \"reset lay\" did not list Reset Layout first (%1)")
                        .arg(shown.empty() ? QStringLiteral("nothing") : shown.front()->id);
    } else {
        if (first->text(1) != QStringLiteral("Windows > Layout") || first->text(2) != resetKey) {
            failures << QStringLiteral(
                            "Find Command: Reset Layout's row says '%1' and '%2', not 'Windows > Layout' "
                            "and its remapped key %3")
                            .arg(first->text(1), first->text(2), resetKey);
        }
        if (!first->data(0, Qt::AccessibleTextRole).toString().contains(resetKey)) {
            failures << QStringLiteral("Find Command: Reset Layout's accessible name '%1' lacks its key")
                            .arg(first->data(0, Qt::AccessibleTextRole).toString());
        }
    }
    if (!outputDirectory.isEmpty()) {
        const QDir out(outputDirectory);
        search->grab().save(out.filePath(QStringLiteral("command_search.png")));
        saveScreen(window, search->frameGeometry(),
                   out.filePath(QStringLiteral("command_search_screen.png")));
    }
    int resets = 0;
    const QMetaObject::Connection counting =
        QObject::connect(reset, &QAction::triggered, [&resets] { ++resets; });
    sendKey(search->searchBox(), Qt::Key_Return);
    settle();
    QObject::disconnect(counting);
    if (resets != 1 || window->commandSearch() != nullptr) {
        failures << QStringLiteral("Find Command: Enter ran Reset Layout %1 times, and %2 the popup")
                        .arg(resets)
                        .arg(window->commandSearch() != nullptr ? QStringLiteral("kept")
                                                                : QStringLiteral("closed"));
    }
    hotkeys->setMap(saved);

    // A brush by name selects it.
    StrokeController* strokes = window->strokes();
    const sculpt::BrushKind brushBefore = strokes->brush();
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    focusViewport(window);
    search = openSearch(window, QStringLiteral("smooth"));
    if (search != nullptr) {
        // A copy: Enter runs the entry and the popup, with its entries, is deleted.
        const SearchEntry* entry = search->currentEntry();
        const QString chosen = entry != nullptr ? entry->id : QStringLiteral("nothing");
        sendKey(search->searchBox(), Qt::Key_Return);
        settle();
        if (strokes->brush() != sculpt::BrushKind::Smooth) {
            failures << QStringLiteral("Find Command: \"smooth\" and Enter chose %1, not the Smooth brush")
                            .arg(chosen);
        }
        if (!viewportFocused(window)) {
            failures << QStringLiteral(
                            "Find Command: after running a command the focus is on %1, not the viewport")
                            .arg(focusText());
        }
    }

    // A stamp by name: Down to it, Enter gives it to the brush.
    const sculpt::StampOptions stampBefore = strokes->activePreset().stamp;
    QString stamp;
    for (const LibraryItem& item : window->stampDock()->library()->items()) {
        if (!item.name.isEmpty() && item.name.toStdString() != stampBefore.image) {
            stamp = item.name;
            break;
        }
    }
    search = stamp.isEmpty() ? nullptr : openSearch(window, stamp);
    if (search != nullptr) {
        const QString id = QStringLiteral("stamp:") + stamp;
        for (std::size_t step = 0; step < search->shownEntries().size(); ++step) {
            const SearchEntry* current = search->currentEntry();
            if (current == nullptr || current->id == id) {
                break;
            }
            sendKey(search->searchBox(), Qt::Key_Down);
        }
        // A copy: Enter runs the entry and the popup, with its entries, is deleted.
        const SearchEntry* entry = search->currentEntry();
        const QString chosen = entry != nullptr ? entry->id : QStringLiteral("nothing");
        sendKey(search->searchBox(), Qt::Key_Return);
        settle();
        const sculpt::StampOptions& now = strokes->activePreset().stamp;
        if (chosen != id || !now.enabled || now.image != stamp.toStdString()) {
            failures << QStringLiteral(
                            "Find Command: typing the stamp '%1' and Enter did not give it to the brush")
                            .arg(stamp);
        } else {
            notes << QStringLiteral("Find Command: chose the stamp %1 by name").arg(stamp);
        }
        window->stampDock()->choose(stampBefore.enabled ? QString::fromStdString(stampBefore.image)
                                                        : QString());
    }

    // A command that cannot run now (Favourites, with no library focused) is listed as unavailable,
    // and Enter on it does nothing; Esc closes, the focus goes back.
    search = openSearch(window, QStringLiteral("remove favourites"));
    if (search != nullptr) {
        const SearchEntry* current = search->currentEntry();
        QTreeWidgetItem* row = search->results()->currentItem();
        if (current == nullptr || current->id != QStringLiteral("library.toggleFavourite") ||
            current->available || row == nullptr || !row->text(1).contains(QStringLiteral("unavailable"))) {
            failures << QStringLiteral("Find Command: Favourites is not listed as unavailable (%1, '%2')")
                            .arg(current != nullptr ? current->id : QStringLiteral("nothing"),
                                 row != nullptr ? row->text(1) : QString());
        }
        sendKey(search->searchBox(), Qt::Key_Return);
        settle();
        if (window->commandSearch() != search) {
            failures << QStringLiteral("Find Command: Enter on an unavailable command closed the popup");
        }
        if (window->commandSearch() != nullptr) {
            sendKey(window->commandSearch()->searchBox(), Qt::Key_Escape);
            settle();
        }
        if (window->commandSearch() != nullptr) {
            failures << QStringLiteral("Find Command: Esc did not close it");
        } else if (!viewportFocused(window)) {
            failures << QStringLiteral("Find Command: after Esc the focus is on %1, not the viewport")
                            .arg(focusText());
        }
    }
    strokes->setBrush(brushBefore);
}

void checkKeysAndLeftovers(MainWindow* window, QStringList& notes, QStringList& failures) {
    // One command each for the new keys, so none of them is shadowed.
    const input::HotkeyMap& map = window->hotkeys()->map();
    for (const char* key : {"Shift+Space", "F3"}) {
        if (const auto users = map.actionsUsing(key); users.size() != 1) {
            failures
                << QStringLiteral("%1 is bound to %2 commands").arg(QLatin1String(key)).arg(users.size());
        }
    }
    // Favourites in the Edit menu, enabled only while a library has the focus.
    QAction* favourite = window->hotkeys()->action(QStringLiteral("library.toggleFavourite"));
    if (favourite == nullptr || menuPathOf(favourite) != QStringList{QStringLiteral("Edit")}) {
        failures << QStringLiteral("Add to or Remove from Favourites is not in the Edit menu");
    } else {
        focusViewport(window);
        const bool offInViewport = !favourite->isEnabled();
        showPanel(window->stampDock());
        window->stampDock()->library()->grid()->setFocus(Qt::OtherFocusReason);
        settle();
        const bool onInLibrary =
            QApplication::focusWidget() != window->stampDock()->library()->grid() || favourite->isEnabled();
        if (!offInViewport || !onInLibrary) {
            failures << QStringLiteral("Favourites is %1 in the viewport and %2 in the stamp library")
                            .arg(offInViewport ? QStringLiteral("disabled") : QStringLiteral("enabled"),
                                 favourite->isEnabled() ? QStringLiteral("enabled")
                                                        : QStringLiteral("disabled"));
        }
    }

    // The Alt letter of a control in a collapsed section expands it and focuses the control.
    PropertiesDock* properties = window->propertiesDock();
    CollapsibleSection* section = properties->section(PropertiesDock::Section::Stroke);
    const bool expandedBefore = section->isExpanded();
    section->setExpanded(true);
    settle();
    QWidget* target = nullptr;
    QKeySequence letter;
    for (QAbstractButton* button : section->body()->findChildren<QAbstractButton*>()) {
        if (!QKeySequence::mnemonic(button->text()).isEmpty() && button->isEnabled()) {
            target = button;
            letter = QKeySequence::mnemonic(button->text());
            break;
        }
    }
    for (QLabel* label : section->body()->findChildren<QLabel*>()) {
        if (target == nullptr && label->buddy() != nullptr && label->buddy()->isEnabled() &&
            !QKeySequence::mnemonic(label->text()).isEmpty()) {
            target = label->buddy();
            letter = QKeySequence::mnemonic(label->text());
        }
    }
    if (QKeySequence::mnemonic(QStringLiteral("&x")).isEmpty()) {
        // Qt gives no mnemonics where the platform has none (macOS): nothing to press.
        notes << QStringLiteral("collapsed mnemonics: none on this platform");
    } else if (target == nullptr) {
        failures << QStringLiteral(
            "collapsed mnemonics: the Stroke section has no control with an Alt letter");
    } else {
        showPanel(properties);
        section->setExpanded(false);
        window->centralWidget()->setFocus(Qt::OtherFocusReason);
        settle();
        const QKeyCombination combination = letter[0];
        sendKey(window, combination.key(), combination.keyboardModifiers());
        settle();
        if (!section->isExpanded() || QApplication::focusWidget() != target) {
            failures << QStringLiteral(
                            "collapsed mnemonics: %1 left the Stroke section %2 and the focus on %3")
                            .arg(letter.toString(QKeySequence::NativeText),
                                 section->isExpanded() ? QStringLiteral("expanded")
                                                       : QStringLiteral("collapsed"),
                                 focusText());
        } else {
            notes << QStringLiteral("collapsed mnemonics: %1 expanded Stroke and focused its control")
                         .arg(letter.toString(QKeySequence::NativeText));
        }
    }
    section->setExpanded(expandedBefore);
    window->centralWidget()->setFocus(Qt::OtherFocusReason);
    settle();
}

} // namespace

QStringList runQuickCommandChecks(MainWindow* window, const QString& outputDirectory, QStringList& notes) {
    QStringList failures;
    checkQuickPopup(window, outputDirectory, notes, failures);
    checkFindCommand(window, outputDirectory, notes, failures);
    checkKeysAndLeftovers(window, notes, failures);
    return failures;
}

} // namespace cumadh::app
