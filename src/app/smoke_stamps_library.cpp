// The library checks of `cumadh --smoke-stamps` (smoke_stamps.h: keyboard, grid, popups): the
// Stamps, Stencils and Brush Presets grids (library_view.h) and their popups at the Properties
// panel's buttons (library_popup.h).

#include "app/alpha_shelf.h"
#include "app/app_settings.h"
#include "app/dock_panels.h"
#include "app/hotkeys.h"
#include "app/library_popup.h"
#include "app/library_view.h"
#include "app/main_window.h"
#include "app/preset_dock.h"
#include "app/properties/brush_section.h"
#include "app/properties/stamp_section.h"
#include "app/properties/stencil_section.h"
#include "app/properties_dock.h"
#include "app/smoke_stamps.h"
#include "app/stamp_dock.h"
#include "app/stencil_controller.h"
#include "app/stencil_dock.h"
#include "app/stroke_controller.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListView>
#include <QPixmap>
#include <QPushButton>
#include <QScreen>
#include <QTimer>
#include <QToolButton>

namespace cumadh::app {
namespace {

void pump(int milliseconds) {
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

void sendKey(QWidget* target, int key) {
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &press);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &release);
}

LibraryPopup* openPopup() {
    QCoreApplication::processEvents();
    return qobject_cast<LibraryPopup*>(QApplication::activePopupWidget());
}

// After a popup closed: its deferred delete done, the focus settled.
void settle() {
    pump(50);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    pump(20);
}

QString stampOf(StrokeController* strokes) {
    const sculpt::StampOptions& stamp = strokes->preset(sculpt::BrushKind::Sculpt).stamp;
    return stamp.enabled ? QString::fromStdString(stamp.image) : QString();
}

} // namespace

void StampsSmokeTest::checkKeyboardSelection() {
    StrokeController* strokes = m_window->strokes();
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    LibraryView* stamps = m_window->stampDock()->library();
    QListView* grid = stamps->grid();
    m_window->stampDock()->raise();
    pump(50);
    grid->setFocus(Qt::OtherFocusReason);
    check(stamps->hasCurrent() && stamps->currentName().isEmpty(),
          QStringLiteral("Sculpt's current stamp picture is not None"));
    const QStringList names = stamps->shownNames();
    // Arrows move without choosing; Enter chooses (library_view.h).
    sendKey(grid, Qt::Key_Right);
    check(stamps->currentName() == names.value(1) && stampOf(strokes).isEmpty(),
          QStringLiteral("Right in the Stamps grid did not move to the first stamp, or chose it"));
    sendKey(grid, Qt::Key_Return);
    check(stampOf(strokes) == names.value(1),
          QStringLiteral("Enter in the Stamps grid did not give the brush the first stamp"));
    // The Properties panel's Stamp button names the stamp chosen, with its picture.
    QToolButton* stampButton = m_window->propertiesDock()->stamp()->stampButton();
    check(stampButton->text() == names.value(1) && !stampButton->icon().isNull(),
          QStringLiteral("the Properties Stamp button shows '%1', not the chosen stamp '%2' and its picture")
              .arg(stampButton->text(), names.value(1)));
    check(stamps->inUse() == names.value(1), QStringLiteral("the chosen stamp is not marked in use"));
    sendKey(grid, Qt::Key_Right);
    sendKey(grid, Qt::Key_Return);
    check(stampOf(strokes) == names.value(2),
          QStringLiteral("Right and Enter did not choose the second stamp"));
    sendKey(grid, Qt::Key_Home);
    sendKey(grid, Qt::Key_Return);
    check(stampOf(strokes).isEmpty(),
          QStringLiteral("Home and Enter (None) did not turn the brush's stamp off"));
    // The grid follows the brush: Repeat's default stamp is current when Repeat is chosen.
    strokes->setBrush(sculpt::BrushKind::Repeat);
    check(stamps->currentName() == QStringLiteral("Crater") && stamps->inUse() == QStringLiteral("Crater"),
          QStringLiteral("the Stamps grid does not show the Repeat brush's stamp"));
    strokes->setBrush(sculpt::BrushKind::Sculpt);

    LibraryView* stencils = m_window->stencilDock()->library();
    m_window->stencilDock()->raise();
    pump(50);
    stencils->grid()->setFocus(Qt::OtherFocusReason);
    sendKey(stencils->grid(), Qt::Key_Home);
    sendKey(stencils->grid(), Qt::Key_Right);
    sendKey(stencils->grid(), Qt::Key_Return);
    StencilController* stencil = m_window->stencil();
    check(stencil->hasStencil() && stencil->name() == stencils->shownNames().value(1),
          QStringLiteral("Right and Enter in the Stencils grid did not choose the first stencil"));
    sendKey(stencils->grid(), Qt::Key_Home);
    sendKey(stencils->grid(), Qt::Key_Return);
    check(!stencil->hasStencil(), QStringLiteral("Home and Enter (None) did not remove the stencil"));
    m_window->stampDock()->raise();
}

void StampsSmokeTest::checkLibraryGrid() {
    StrokeController* strokes = m_window->strokes();
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    LibraryView* stamps = m_window->stampDock()->library();
    LibraryStore* store = stamps->store();
    QListView* grid = stamps->grid();
    m_window->stampDock()->raise();
    pump(50);
    const int all = static_cast<int>(stamps->shownNames().size());

    // Search: a tag of the default library's index narrows the grid to the items that carry it.
    const QString tag = QStringLiteral("pattern");
    QStringList expected;
    for (const AlphaShelf::Item& item : m_window->stamps()->items()) {
        if (item.tags.contains(tag, Qt::CaseInsensitive) || item.name.contains(tag, Qt::CaseInsensitive)) {
            expected << item.name;
        }
    }
    stamps->searchBox()->setFocus(Qt::OtherFocusReason);
    stamps->searchBox()->setText(tag);
    const QStringList found = stamps->shownNames();
    check(!expected.isEmpty() && expected.size() < all - 1 && found == expected,
          QStringLiteral("searching '%1' shows %2, not the stamps tagged so: %3")
              .arg(tag, found.join(QLatin1Char(',')), expected.join(QLatin1Char(','))));
    m_notes << QStringLiteral("search '%1': %2 of %3 stamps").arg(tag).arg(found.size()).arg(all - 1);
    sendKey(stamps->searchBox(), Qt::Key_Escape);
    check(stamps->searchBox()->text().isEmpty() && stamps->shownNames().size() == all,
          QStringLiteral("Esc in the search box did not clear the search"));

    // A favourite comes first, under Favourites, and stays one after the store is read again.
    QAction* favourite = m_window->hotkeys()->action(QStringLiteral("library.toggleFavourite"));
    check(favourite != nullptr && favourite->shortcut() == QKeySequence(QStringLiteral("Ctrl+D")),
          QStringLiteral("Add to or Remove from Favourites is not in the hotkey table with Ctrl+D"));
    const QString noise = QStringLiteral("Noise");
    grid->setFocus(Qt::OtherFocusReason);
    stamps->setCurrentName(noise);
    if (favourite != nullptr && QApplication::focusWidget() == grid) {
        favourite->trigger(); // as its key does, on the focused grid's current item
    } else {
        stamps->toggleFavourite();
        m_notes << QStringLiteral("grid not focused: the favourite toggled directly");
    }
    const auto favouriteFirst = [stamps, &noise] {
        const QStringList names = stamps->shownNames();
        const std::vector<LibraryView::Section> sections = stamps->shownSections();
        return names.size() > 1 && names[1] == noise && sections[1] == LibraryView::Section::Favourites;
    };
    check(store->isFavourite(noise) && favouriteFirst(),
          QStringLiteral("the favourite Noise is not first, under Favourites: %1")
              .arg(stamps->shownNames().join(QLatin1Char(','))));
    // Its tile says so in words (row 0 None, row 1 the heading, row 2 the favourite).
    const QString spoken = grid->model()->index(2, 0).data(Qt::AccessibleTextRole).toString();
    check(spoken.contains(QStringLiteral("favourite")),
          QStringLiteral("the favourite's accessible name is '%1'").arg(spoken));
    store->reload();
    LibraryStore fresh(store->key(), nullptr);
    check(favouriteFirst() && fresh.isFavourite(noise),
          QStringLiteral("the favourite did not survive reading the library's settings again"));

    // A choice goes to the front of Recent.
    stamps->setCurrentName(QStringLiteral("Crater"));
    sendKey(grid, Qt::Key_Return);
    const std::vector<LibraryView::Section> sections = stamps->shownSections();
    const QStringList names = stamps->shownNames();
    int firstRecent = -1;
    for (std::size_t i = 0; i < sections.size(); ++i) {
        if (sections[i] == LibraryView::Section::Recent) {
            firstRecent = static_cast<int>(i);
            break;
        }
    }
    check(store->recent().value(0) == QStringLiteral("Crater") && firstRecent >= 0 &&
              names.value(firstRecent) == QStringLiteral("Crater") &&
              stampOf(strokes) == QStringLiteral("Crater"),
          QStringLiteral("choosing Crater did not put it first in Recent: %1")
              .arg(names.join(QLatin1Char(','))));
    m_notes << QStringLiteral("grid after a favourite and a choice: %1").arg(names.join(QLatin1Char(',')));

    // An item deleted since leaves Favourites and Recent when the library is filled again.
    const QString ghost = QStringLiteral("Deleted Ghost");
    store->setFavourite(ghost, true);
    store->noteUsed(ghost);
    stamps->setItems(stamps->items());
    check(!store->isFavourite(ghost) && !store->recent().contains(ghost) &&
              !LibraryStore(store->key(), nullptr).isFavourite(ghost),
          QStringLiteral("a deleted item stayed in Favourites or Recent"));

    // The Properties preset popup and Find Command choose a preset the tray's search hides.
    {
        PresetDock* presets = m_window->presetDock();
        const std::vector<LibraryItem>& items = presets->library()->items();
        const QString inUse = presets->library()->inUse();
        QString other;
        for (const LibraryItem& item : items) {
            if (!item.name.isEmpty() && item.name != inUse) {
                other = item.name;
                break;
            }
        }
        presets->library()->searchBox()->setText(QStringLiteral("zzzz no such preset"));
        const bool hidden = !presets->library()->shownNames().contains(other);
        check(
            !other.isEmpty() && hidden && presets->load(other) &&
                QString::fromStdString(strokes->preset(strokes->brush()).name) == other,
            QStringLiteral("choosing the brush preset '%1' the tray's search hides did nothing").arg(other));
        presets->library()->searchBox()->clear();
    }

    store->setFavourite(noise, false);
    m_window->stampDock()->choose(QString());
}

void StampsSmokeTest::checkPopups() {
    StrokeController* strokes = m_window->strokes();
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    m_window->stampDock()->choose(QStringLiteral("Round Hard"));
    QToolButton* button = m_window->propertiesDock()->stamp()->stampButton();
    showPanel(m_window->propertiesDock());
    pump(50);

    // Enter chooses and closes; the focus goes back to the button.
    button->setFocus(Qt::OtherFocusReason);
    button->click();
    LibraryPopup* popup = openPopup();
    check(popup != nullptr,
          QStringLiteral("the Properties Stamp button did not open the stamp library popup"));
    if (popup != nullptr) {
        LibraryView* library = popup->library();
        const QRect screen = button->screen()->availableGeometry();
        check(screen.contains(popup->frameGeometry()),
              QStringLiteral("the stamp popup is not wholly on screen"));
        check(library->grid()->hasFocus() && library->currentName() == QStringLiteral("Round Hard"),
              QStringLiteral("the stamp popup is not focused on the stamp in use"));
        if (!m_outputDirectory.isEmpty()) {
            pump(150);
            popup->grab().save(QDir(m_outputDirectory).filePath(QStringLiteral("popup_stamp.png")));
            // The screen around the button and the popup, as seen.
            const QRect around = popup->frameGeometry()
                                     .united(QRect(button->mapToGlobal(QPoint(0, 0)), button->size()))
                                     .adjusted(-40, -40, 40, 40)
                                     .intersected(screen);
            button->screen()
                ->grabWindow(0, around.x() - button->screen()->geometry().x(),
                             around.y() - button->screen()->geometry().y(), around.width(), around.height())
                .save(QDir(m_outputDirectory).filePath(QStringLiteral("popup_stamp_screen.png")));
        }
        const QStringList names = library->shownNames();
        const QString next = names.value(names.indexOf(QStringLiteral("Round Hard")) + 1);
        sendKey(library->grid(), Qt::Key_Right);
        sendKey(library->grid(), Qt::Key_Return);
        settle();
        check(openPopup() == nullptr, QStringLiteral("the stamp popup did not close after a choice"));
        check(stampOf(strokes) == next,
              QStringLiteral("Enter in the stamp popup gave the brush '%1', not '%2'")
                  .arg(stampOf(strokes), next));
        check(QApplication::focusWidget() == button,
              QStringLiteral("the focus did not go back to the Stamp button after a choice"));
        m_notes << QStringLiteral("stamp popup: chose %1 with Right and Enter").arg(next);
    }

    // Esc clears a search first, then closes without a change.
    const QString before = stampOf(strokes);
    button->click();
    popup = openPopup();
    check(popup != nullptr, QStringLiteral("the stamp popup did not open again"));
    if (popup != nullptr) {
        LibraryView* library = popup->library();
        library->searchBox()->setFocus(Qt::OtherFocusReason);
        library->searchBox()->setText(QStringLiteral("noise"));
        sendKey(library->searchBox(), Qt::Key_Escape);
        check(openPopup() == popup && library->searchBox()->text().isEmpty(),
              QStringLiteral("the first Esc in the popup's search box did not just clear it"));
        sendKey(library->grid(), Qt::Key_Right);
        sendKey(library->grid(), Qt::Key_Escape);
        settle();
        check(openPopup() == nullptr && stampOf(strokes) == before,
              QStringLiteral("Esc did not close the stamp popup unchanged"));
        check(QApplication::focusWidget() == button,
              QStringLiteral("the focus did not go back to the Stamp button after Esc"));
    }

    // A popup deleted while its grid still has the focus (its hide did not move the focus back,
    // as when Windows refuses to activate the main window): the grid giving the focus up
    // disables the shared Favourites action, and that change must not reach the half-destroyed
    // library view (an access violation in an earlier build).
    button->click();
    popup = openPopup();
    if (popup != nullptr) {
        popup->library()->grid()->setFocus(Qt::OtherFocusReason);
        check(popup->library()->grid()->hasFocus(),
              QStringLiteral("the stamp popup's grid did not take the focus before its delete"));
        delete popup;
        settle();
        button->setFocus(Qt::OtherFocusReason);
        check(openPopup() == nullptr, QStringLiteral("a deleted stamp popup is still open"));
    }

    // Near the screen's bottom right corner: opens above its button, inside the screen.
    {
        auto* corner = new QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint);
        const QRect screen = button->screen()->availableGeometry();
        corner->resize(40, 20);
        corner->move(screen.right() - 40, screen.bottom() - 20);
        corner->show();
        auto* edge = new LibraryPopup(*m_window->stampDock()->library(), QStringLiteral("edge"), corner);
        edge->open();
        pump(50);
        const QRect at = edge->frameGeometry();
        check(screen.contains(at) && at.bottom() <= corner->frameGeometry().top(),
              QStringLiteral("a popup at the screen's corner is not above its button and on screen"));
        edge->close();
        corner->deleteLater();
        settle();
    }

    // The Stencil button's popup chooses; Show in Tray opens the full panel.
    StencilController* stencil = m_window->stencil();
    QToolButton* stencilButton = m_window->propertiesDock()->stencil()->stencilButton();
    stencilButton->click();
    popup = openPopup();
    check(popup != nullptr, QStringLiteral("the Properties Stencil button did not open the stencil popup"));
    if (popup != nullptr) {
        const QString first = popup->library()->shownNames().value(1);
        sendKey(popup->library()->grid(), Qt::Key_Home);
        sendKey(popup->library()->grid(), Qt::Key_Right);
        sendKey(popup->library()->grid(), Qt::Key_Return);
        settle();
        check(stencil->name() == first && openPopup() == nullptr,
              QStringLiteral("the stencil popup did not choose '%1' and close").arg(first));
    }
    m_window->stampDock()->raise();
    stencilButton->click();
    popup = openPopup();
    if (popup != nullptr) {
        popup->showInTrayButton()->click();
        settle();
        check(openPopup() == nullptr && panelOnScreen(m_window->stencilDock()) &&
                  m_window->stencilDock()->isAncestorOf(QApplication::focusWidget()),
              QStringLiteral("Show in Tray did not bring the Stencils panel forward, focused"));
    }
    stencil->choose(QString());

    // The Brush section's preset button: names the brush's preset, loads the one chosen.
    QToolButton* presetButton = m_window->propertiesDock()->brush()->presetButton();
    check(presetButton->text() == QString::fromStdString(strokes->preset(sculpt::BrushKind::Sculpt).name),
          QStringLiteral("the preset button shows '%1'").arg(presetButton->text()));
    presetButton->click();
    popup = openPopup();
    check(popup != nullptr,
          QStringLiteral("the Brush section's preset button did not open the presets popup"));
    if (popup != nullptr) {
        popup->library()->setCurrentName(QStringLiteral("Flatten"));
        sendKey(popup->library()->grid(), Qt::Key_Return);
        settle();
        check(openPopup() == nullptr && strokes->brush() == sculpt::BrushKind::Flatten &&
                  presetButton->text() == QStringLiteral("Flatten") &&
                  QApplication::focusWidget() == presetButton,
              QStringLiteral(
                  "choosing Flatten in the presets popup did not load it, close and focus the button "
                  "(brush button '%1')")
                  .arg(presetButton->text()));
    }
    strokes->applyPreset(sculpt::defaultBrushPreset(sculpt::BrushKind::Flatten));
    strokes->setBrush(sculpt::BrushKind::Sculpt);
    m_window->stampDock()->choose(QString());
    m_window->stampDock()->raise();
}

} // namespace cumadh::app
