#include "app/command_search.h"

#include "app/item_delegate.h"

#include <QGuiApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QScreen>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <tuple>

namespace cumadh::app {
namespace {

enum Column { NameColumn, WhereColumn, KeyColumn, ColumnCount };
constexpr int kEntryRole = Qt::UserRole; // the entry's index in m_entries
constexpr int kRowsShown = 12;           // rows before the list scrolls

// Lower case, without mnemonic ampersands ("&&" stays one '&') or ellipses, single spaces.
QString searchable(QString text) {
    text.replace(QStringLiteral("&&"), QStringLiteral("\x01"));
    text.remove(QLatin1Char('&'));
    text.replace(QStringLiteral("\x01"), QStringLiteral("&"));
    text.remove(QChar(0x2026));
    return text.toLower().simplified();
}

// True if `word` begins one of the words of `text` (lower case, searchable()).
bool startsAWord(const QString& text, const QString& word) {
    for (qsizetype at = text.indexOf(word); at >= 0; at = text.indexOf(word, at + 1)) {
        if (at == 0 || !text[at - 1].isLetterOrNumber()) {
            return true;
        }
    }
    return false;
}

} // namespace

std::vector<int> rankEntries(const std::vector<SearchEntry>& entries, const QString& query, int limit) {
    const QStringList words = searchable(query).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    std::vector<int> order;
    if (words.isEmpty()) {
        for (int i = 0; i < static_cast<int>(entries.size()) && i < limit; ++i) {
            order.push_back(i);
        }
        return order;
    }
    const QString phrase = words.join(QLatin1Char(' '));
    // (tier, kind, not exact, name length, index): the smaller the better.
    using Score = std::tuple<int, int, int, qsizetype, int>;
    std::vector<Score> scored;
    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
        const SearchEntry& entry = entries[static_cast<std::size_t>(i)];
        const QString name = searchable(entry.name);
        const QString all = name + QLatin1Char(' ') + searchable(entry.where) + QLatin1Char(' ') +
                            searchable(entry.keywords.join(QLatin1Char(' ')));
        bool atStarts = true;
        bool inName = true;
        bool anywhere = true;
        for (const QString& word : words) {
            atStarts = atStarts && startsAWord(name, word);
            inName = inName && name.contains(word);
            anywhere = anywhere && all.contains(word);
        }
        if (!anywhere) {
            continue;
        }
        const int tier = atStarts ? 0 : (inName ? 1 : 2);
        const int kind = entry.kind == SearchEntry::Kind::Command ? 0 : 1;
        scored.emplace_back(tier, kind, name == phrase ? 0 : 1, name.size(), i);
    }
    std::sort(scored.begin(), scored.end());
    for (std::size_t k = 0; k < scored.size() && static_cast<int>(k) < limit; ++k) {
        order.push_back(std::get<4>(scored[k]));
    }
    return order;
}

CommandSearch::CommandSearch(std::vector<SearchEntry> entries, QWidget* returnFocusTo, QWidget* parent)
    : QFrame(parent, Qt::Popup), m_entries(std::move(entries)), m_returnFocusTo(returnFocusTo) {
    setAttribute(Qt::WA_DeleteOnClose);
    setFrameShape(QFrame::StyledPanel);
    setObjectName(QStringLiteral("commandSearch"));
    setAccessibleName(tr("Find Command"));

    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("commandSearch.search"));
    m_search->setPlaceholderText(tr("Find a command, brush, stamp, stencil, preset or panel"));
    m_search->setAccessibleName(tr("Find a command, brush, stamp, stencil, preset or panel"));
    m_search->setClearButtonEnabled(true);

    m_results = new QTreeWidget(this);
    m_results->setObjectName(QStringLiteral("commandSearch.results"));
    m_results->setAccessibleName(tr("Matching commands and items"));
    m_results->setColumnCount(ColumnCount);
    m_results->setHeaderHidden(true);
    m_results->setRootIsDecorated(false);
    m_results->setUniformRowHeights(true);
    m_results->setAllColumnsShowFocus(true);
    m_results->setSelectionMode(QAbstractItemView::SingleSelection);
    m_results->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_results->header()->setStretchLastSection(false);
    m_results->header()->setSectionResizeMode(NameColumn, QHeaderView::Stretch);
    m_results->header()->setSectionResizeMode(WhereColumn, QHeaderView::ResizeToContents);
    m_results->header()->setSectionResizeMode(KeyColumn, QHeaderView::ResizeToContents);
    installItemDelegate(m_results); // a selection and focus frame in both themes

    m_count = new QLabel(this);
    m_count->setObjectName(QStringLiteral("commandSearch.count"));

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_search);
    layout->addWidget(m_results, 1);
    layout->addWidget(m_count);
    QWidget::setTabOrder(m_search, m_results);

    connect(m_search, &QLineEdit::textChanged, this, &CommandSearch::refresh);
    connect(m_results, &QTreeWidget::itemClicked, this, &CommandSearch::runCurrent);
    m_search->installEventFilter(this);
    m_results->installEventFilter(this);
    refresh();
}

void CommandSearch::refresh() {
    m_shown = rankEntries(m_entries, m_search->text(), kMaxResults);
    m_results->clear();
    const QColor greyed = palette().color(QPalette::Disabled, QPalette::Text);
    for (const int index : m_shown) {
        const SearchEntry& entry = m_entries[static_cast<std::size_t>(index)];
        //: %1 a menu path or a kind ("Windows > Layout", "Stamp"); said of a command that cannot run now
        const QString where = entry.available ? entry.where : tr("%1, unavailable now").arg(entry.where);
        auto* item = new QTreeWidgetItem(m_results, {entry.name, where, entry.shortcut});
        item->setData(NameColumn, kEntryRole, index);
        item->setTextAlignment(KeyColumn, Qt::AlignRight | Qt::AlignVCenter);
        //: The accessible name of a Find Command result: %1 name, %2 menu path or kind, %3 its key
        const QString spoken = entry.shortcut.isEmpty()
                                   ? tr("%1, %2, no key").arg(entry.name, where)
                                   : tr("%1, %2, key %3").arg(entry.name, where, entry.shortcut);
        for (int column = 0; column < ColumnCount; ++column) {
            item->setData(column, Qt::AccessibleTextRole, spoken);
            item->setData(column, Qt::AccessibleDescriptionRole, entry.description);
            item->setToolTip(column, entry.description);
            if (!entry.available) {
                item->setForeground(column, greyed); // and "unavailable now" in words
            }
        }
    }
    if (m_results->topLevelItemCount() > 0) {
        m_results->setCurrentItem(m_results->topLevelItem(0));
    }
    const int count = static_cast<int>(m_shown.size());
    QString text;
    if (count == 0) {
        text = tr("Nothing matches. Try fewer or shorter words.");
    } else if (count == kMaxResults) {
        text = tr("The first %1 results: type more words to narrow them.").arg(kMaxResults);
    } else {
        text = tr("%n result(s)", nullptr, count);
    }
    m_count->setText(text);
    m_search->setAccessibleDescription(text);
}

std::vector<const SearchEntry*> CommandSearch::shownEntries() const {
    std::vector<const SearchEntry*> shown;
    for (const int index : m_shown) {
        shown.push_back(&m_entries[static_cast<std::size_t>(index)]);
    }
    return shown;
}

const SearchEntry* CommandSearch::currentEntry() const {
    const QTreeWidgetItem* item = m_results->currentItem();
    if (item == nullptr) {
        return nullptr;
    }
    return &m_entries[static_cast<std::size_t>(item->data(NameColumn, kEntryRole).toInt())];
}

void CommandSearch::runCurrent() {
    const SearchEntry* entry = currentEntry();
    if (entry == nullptr || !entry->available || !entry->run) {
        return; // a greyed command does nothing
    }
    const std::function<void()> run = entry->run; // the popup is gone once closed
    close();
    run();
}

void CommandSearch::openOver(const QRect& windowArea) {
    const int rowHeight = std::max(m_results->sizeHintForRow(0), fontMetrics().height() + 6);
    m_results->setMinimumHeight(kRowsShown * rowHeight + 2 * m_results->frameWidth());
    const int width = std::clamp(windowArea.width() / 2, 30 * fontMetrics().averageCharWidth(),
                                 70 * fontMetrics().averageCharWidth());
    adjustSize();
    const QSize size(width, sizeHint().height());
    resize(size);
    QRect place(QPoint(windowArea.center().x() - width / 2, windowArea.top() + fontMetrics().height()), size);
    if (const QScreen* screen = QGuiApplication::screenAt(windowArea.center())) {
        const QRect area = screen->availableGeometry();
        place.moveLeft(std::max(area.left(), std::min(place.left(), area.right() - size.width() + 1)));
        place.moveTop(std::max(area.top(), std::min(place.top(), area.bottom() - size.height() + 1)));
    }
    move(place.topLeft());
    show();
    m_search->setFocus(Qt::PopupFocusReason);
}

bool CommandSearch::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::KeyPress) {
        return QFrame::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    switch (key->key()) {
    case Qt::Key_Escape: close(); return true;
    case Qt::Key_Return:
    case Qt::Key_Enter: runCurrent(); return true;
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
        if (watched == m_search) { // the list moves while the typing goes on
            QKeyEvent copy(key->type(), key->key(), key->modifiers(), key->text());
            QCoreApplication::sendEvent(m_results, &copy);
            return true;
        }
        break;
    default: break;
    }
    return QFrame::eventFilter(watched, event);
}

void CommandSearch::hideEvent(QHideEvent* event) {
    QFrame::hideEvent(event);
    if (m_returnFocusTo != nullptr) {
        m_returnFocusTo->activateWindow();
        m_returnFocusTo->setFocus(Qt::PopupFocusReason);
    }
}

} // namespace cumadh::app
