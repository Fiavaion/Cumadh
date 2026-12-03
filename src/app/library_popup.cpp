#include "app/library_popup.h"

#include "app/library_view.h"
#include "app/widget_keys.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QScreen>
#include <QScrollBar>
#include <QVBoxLayout>

#include <algorithm>

namespace cumadh::app {
namespace {

constexpr int kColumns = 5; // tiles across the popup
constexpr int kRows = 3;    // tiles down before it scrolls

} // namespace

LibraryPopup::LibraryPopup(const LibraryView& source, const QString& title, QWidget* anchor)
    : QFrame(anchor, Qt::Popup), m_anchor(anchor) {
    setAttribute(Qt::WA_DeleteOnClose);
    setFrameShape(QFrame::StyledPanel);
    setObjectName(QStringLiteral("libraryPopup"));
    setAccessibleName(title);

    auto* heading = new QLabel(title, this);
    QFont bold = heading->font();
    bold.setBold(true);
    heading->setFont(bold);
    m_showInTray = new QPushButton(tr("Show in Tray"), this);
    m_showInTray->setObjectName(QStringLiteral("libraryPopup.showInTray"));
    m_showInTray->setToolTip(tr("Close this and show the whole library in its panel in the tool tray"));

    m_library = new LibraryView(source.store(), source.grid()->accessibleName(), this);
    m_library->setChooseOnClick(true);
    m_library->setFavouriteAction(source.favouriteAction());
    m_library->setItems(source.items());
    m_library->setInUse(source.inUse());
    m_library->setCurrentName(source.inUse());
    if (QAction* favourite = source.favouriteAction()) {
        addAction(favourite); // its key works in this window too
    }

    // Room for kColumns x kRows tiles and the scroll bar.
    QListView* grid = m_library->grid();
    const QSize tile = m_library->tileSize();
    const int gap = grid->spacing();
    const int frame = 2 * grid->frameWidth();
    grid->setFixedSize(kColumns * (tile.width() + 2 * gap) + gap + frame +
                           grid->verticalScrollBar()->sizeHint().width(),
                       kRows * (tile.height() + 2 * gap) + gap + frame);

    auto* top = new QHBoxLayout;
    top->addWidget(heading, 1);
    top->addWidget(m_showInTray);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_library, 1);
    // Tab order: the search box, the pictures, Show in Tray.
    QWidget::setTabOrder(m_library->searchBox(), grid);
    QWidget::setTabOrder(grid, m_showInTray);

    connect(m_library, &LibraryView::chosen, this, [this](const QString& name) {
        close(); // first: the focus goes back to the button, then the choice acts
        emit chosen(name);
    });
    connect(m_showInTray, &QPushButton::clicked, this, [this] {
        close();
        emit showInTrayRequested();
    });
    keepKeysForWidgets(this);
}

void LibraryPopup::open() {
    adjustSize();
    const QSize size = sizeHint().expandedTo(minimumSizeHint());
    resize(size);
    QRect place(QPoint(0, 0), size);
    QRect screen;
    if (m_anchor != nullptr) {
        const QPoint below = m_anchor->mapToGlobal(QPoint(0, m_anchor->height()));
        const QPoint above = m_anchor->mapToGlobal(QPoint(0, 0)) - QPoint(0, size.height());
        QScreen* on = m_anchor->screen();
        screen = on != nullptr ? on->availableGeometry() : QRect();
        place.moveTopLeft(below);
        if (screen.isValid() && place.bottom() > screen.bottom() && above.y() >= screen.top()) {
            place.moveTopLeft(above); // no room below: above the button
        }
    }
    if (screen.isValid()) {
        // Inside the screen near its edges (wider than the screen: its left edge in view).
        place.moveLeft(std::max(screen.left(), std::min(place.left(), screen.right() - size.width() + 1)));
        place.moveTop(std::max(screen.top(), std::min(place.top(), screen.bottom() - size.height() + 1)));
    }
    move(place.topLeft());
    show();
    // Laid out at its final size, from the top (None, Favourites, Recent), then the item in use
    // scrolled into view only if it is further down.
    QListView* grid = m_library->grid();
    grid->doItemsLayout();
    grid->scrollToTop();
    grid->setFocus(Qt::PopupFocusReason);
    m_library->setCurrentName(m_library->inUse());
}

void LibraryPopup::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        close(); // the library cleared its search on the first Esc
        return;
    }
    QFrame::keyPressEvent(event);
}

void LibraryPopup::hideEvent(QHideEvent* event) {
    QFrame::hideEvent(event);
    if (m_anchor != nullptr) {
        m_anchor->activateWindow();
        m_anchor->setFocus(Qt::PopupFocusReason);
    }
}

} // namespace cumadh::app
