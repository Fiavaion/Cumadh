#include "app/preferences/hotkey_page.h"

#include "app/hotkeys.h"
#include "app/item_delegate.h"
#include "app/preferences/navigation_text.h"
#include "app/preferences/shortcut_capture_dialog.h"
#include "app/qt_paths.h"
#include "app/widget_keys.h"

#include <QAction>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QTableWidget>
#include <QVBoxLayout>

#include <string>
#include <vector>

namespace cre::app {
namespace {

enum Column { CommandColumn, ShortcutColumn, StatusColumn, ColumnCount };
constexpr int kIdRole = Qt::UserRole;

QString nativeText(const std::string& portable) {
    return QKeySequence::fromString(QString::fromStdString(portable), QKeySequence::PortableText)
        .toString(QKeySequence::NativeText);
}

std::string portableText(const QKeySequence& sequence) {
    return sequence.toString(QKeySequence::PortableText).toStdString();
}

} // namespace

HotkeyPage::HotkeyPage(const input::HotkeyMap& map, const QList<QAction*>& actions, QWidget* parent)
    : QWidget(parent), m_map(map), m_actions(actions), m_scheme(input::builtinSchemes().front()) {
    auto* searchLabel = new QLabel(tr("&Search:"), this);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("Command or shortcut"));
    m_search->setClearButtonEnabled(true);
    m_search->setAccessibleName(tr("Search commands"));
    searchLabel->setBuddy(m_search);
    connect(m_search, &QLineEdit::textChanged, this, &HotkeyPage::applyFilter);

    m_table = new QTableWidget(0, ColumnCount, this);
    m_table->setHorizontalHeaderLabels({tr("Command"), tr("Shortcut"), tr("Status")});
    m_table->setAccessibleName(tr("Hotkeys"));
    m_table->setAccessibleDescription(
        tr("Commands and their shortcuts. Press Enter on a command to change its shortcut."));
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setTabKeyNavigation(false); // Tab leaves the table: no keyboard trap
    m_table->verticalHeader()->hide();
    // A selection fill and focus frame that stand out in every style (item_delegate.h).
    installItemDelegate(m_table);
    m_table->horizontalHeader()->setSectionResizeMode(CommandColumn, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(ShortcutColumn, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(StatusColumn, QHeaderView::ResizeToContents);
    // Double-click changes a shortcut; Enter does too, through eventFilter(), which
    // also stops the key from reaching the dialog (QAbstractItemView passes Enter on
    // after activating, and the dialog would take it as OK).
    connect(m_table, &QTableWidget::itemDoubleClicked, this, [this] { changeSelected(); });
    m_table->installEventFilter(this);
    connect(m_table, &QTableWidget::currentCellChanged, this, &HotkeyPage::updateButtons);

    m_conflictSummary = new QLabel(this);
    m_conflictSummary->setWordWrap(true);
    makeKeyboardReadable(m_conflictSummary);

    m_change = new QPushButton(tr("&Change…"), this);
    m_clear = new QPushButton(tr("C&lear"), this);
    m_reset = new QPushButton(tr("&Reset"), this);
    auto* resetAllButton = new QPushButton(tr("Reset &All"), this);
    auto* importButton = new QPushButton(tr("I&mport…"), this); // Alt+I is the Interface tab
    auto* exportButton = new QPushButton(tr("E&xport…"), this);
    m_change->setToolTip(tr("Record a new shortcut for the selected command"));
    m_clear->setToolTip(tr("Remove the selected command's shortcut"));
    m_reset->setToolTip(tr("Restore the selected command's default shortcut"));
    resetAllButton->setToolTip(tr("Restore every default shortcut"));
    importButton->setToolTip(tr("Load shortcuts from a hotkey file (JSON)"));
    exportButton->setToolTip(tr("Save these shortcuts to a hotkey file (JSON)"));
    connect(m_change, &QPushButton::clicked, this, &HotkeyPage::changeSelected);
    connect(m_clear, &QPushButton::clicked, this, &HotkeyPage::clearSelected);
    connect(m_reset, &QPushButton::clicked, this, &HotkeyPage::resetSelected);
    connect(resetAllButton, &QPushButton::clicked, this, &HotkeyPage::resetAll);
    connect(importButton, &QPushButton::clicked, this, &HotkeyPage::importFile);
    connect(exportButton, &QPushButton::clicked, this, &HotkeyPage::exportFile);

    auto* searchRow = new QHBoxLayout;
    searchRow->addWidget(searchLabel);
    searchRow->addWidget(m_search, 1);
    auto* buttonRow = new QHBoxLayout;
    for (QPushButton* button : {m_change, m_clear, m_reset, resetAllButton}) {
        buttonRow->addWidget(button);
    }
    buttonRow->addStretch(1);
    buttonRow->addWidget(importButton);
    buttonRow->addWidget(exportButton);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(searchRow);
    layout->addWidget(m_table, 1);
    layout->addWidget(m_conflictSummary);
    layout->addLayout(buttonRow);

    rebuildRows();
}

bool HotkeyPage::eventFilter(QObject* watched, QEvent* event) {
    if (watched == m_table && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            changeSelected();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void HotkeyPage::setNavigationScheme(const input::NavigationScheme& scheme) {
    m_scheme = scheme;
    rebuildRows();
}

QString HotkeyPage::nameOf(const QString& id) const {
    for (const QAction* action : m_actions) {
        if (action->objectName() == id) {
            return HotkeyManager::displayName(action);
        }
    }
    return id;
}

void HotkeyPage::rebuildRows() {
    const QString previous = selectedId();
    m_table->setRowCount(0);
    for (const QAction* action : m_actions) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        auto* command = new QTableWidgetItem(HotkeyManager::displayName(action));
        command->setData(kIdRole, action->objectName());
        command->setToolTip(action->statusTip());
        m_table->setItem(row, CommandColumn, command);
        m_table->setItem(row, ShortcutColumn, new QTableWidgetItem);
        m_table->setItem(row, StatusColumn, new QTableWidgetItem);
    }
    // §2: the scheme's mouse bindings, read-only; they change with the scheme.
    for (const input::NavBinding& binding : m_scheme.bindings) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        m_table->setItem(row, CommandColumn, new QTableWidgetItem(describeNavAction(binding.action)));
        m_table->setItem(row, ShortcutColumn, new QTableWidgetItem(describeNavInput(binding)));
        m_table->setItem(
            row, StatusColumn,
            new QTableWidgetItem(tr("Navigation scheme: %1").arg(QString::fromStdString(m_scheme.name))));
    }
    refreshShortcuts();
    for (int row = 0; row < m_table->rowCount(); ++row) {
        if (!previous.isEmpty() && m_table->item(row, CommandColumn)->data(kIdRole).toString() == previous) {
            m_table->setCurrentCell(row, CommandColumn);
        }
    }
    applyFilter();
    updateButtons();
}

void HotkeyPage::refreshShortcuts() {
    const QIcon warning = style()->standardIcon(QStyle::SP_MessageBoxWarning);
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const QString id = m_table->item(row, CommandColumn)->data(kIdRole).toString();
        if (id.isEmpty()) {
            continue; // navigation row
        }
        const std::string shortcut = m_map.shortcut(id.toStdString());
        m_table->item(row, ShortcutColumn)->setText(nativeText(shortcut));
        QTableWidgetItem* status = m_table->item(row, StatusColumn);
        const std::vector<std::string> others = m_map.actionsUsing(shortcut, id.toStdString());
        if (!others.empty()) {
            QStringList names;
            for (const std::string& other : others) {
                names << nameOf(QString::fromStdString(other));
            }
            status->setText(tr("Conflict with %1").arg(names.join(QStringLiteral(", "))));
            status->setIcon(warning);
        } else if (shortcut != m_map.defaultShortcut(id.toStdString())) {
            status->setText(tr("Changed"));
            status->setIcon(QIcon());
        } else {
            status->setText(QString());
            status->setIcon(QIcon());
        }
    }
    const std::size_t conflicts = m_map.conflicts().size();
    m_conflictSummary->setText(
        conflicts == 0
            ? QString()
            : tr("%n shortcut(s) are used by more than one command. Change them before pressing OK.", nullptr,
                 static_cast<int>(conflicts)));
    m_conflictSummary->setVisible(conflicts != 0);
}

void HotkeyPage::applyFilter() {
    const QString filter = m_search->text().trimmed();
    for (int row = 0; row < m_table->rowCount(); ++row) {
        const bool matches =
            filter.isEmpty() ||
            m_table->item(row, CommandColumn)->text().contains(filter, Qt::CaseInsensitive) ||
            m_table->item(row, ShortcutColumn)->text().contains(filter, Qt::CaseInsensitive);
        m_table->setRowHidden(row, !matches);
    }
    // Keep a visible row current and selected, so the keyboard always acts on
    // something the user can see.
    const int current = m_table->currentRow();
    if (current < 0 || m_table->isRowHidden(current)) {
        for (int row = 0; row < m_table->rowCount(); ++row) {
            if (!m_table->isRowHidden(row)) {
                m_table->setCurrentCell(row, CommandColumn);
                break;
            }
        }
    }
}

QString HotkeyPage::selectedId() const {
    const int row = m_table->currentRow();
    if (row < 0 || m_table->isRowHidden(row)) {
        return {};
    }
    return m_table->item(row, CommandColumn)->data(kIdRole).toString();
}

void HotkeyPage::updateButtons() {
    const bool command = !selectedId().isEmpty();
    m_change->setEnabled(command);
    m_clear->setEnabled(command);
    m_reset->setEnabled(command);
}

void HotkeyPage::changeSelected() {
    const QString id = selectedId();
    if (id.isEmpty()) {
        return; // navigation rows are set by the scheme
    }
    const std::optional<QKeySequence> captured = ShortcutCaptureDialog::capture(this, nameOf(id));
    if (!captured) {
        return;
    }
    const std::string shortcut = portableText(*captured);
    const std::vector<std::string> others = m_map.actionsUsing(shortcut, id.toStdString());
    if (!others.empty()) {
        QStringList names;
        for (const std::string& other : others) {
            names << nameOf(QString::fromStdString(other));
        }
        const auto answer = QMessageBox::question(
            this, tr("Shortcut in Use"),
            tr("%1 is already the shortcut for %2.\n\nUse it for %3 instead, and remove it from %2?")
                .arg(captured->toString(QKeySequence::NativeText), names.join(QStringLiteral(", ")),
                     nameOf(id)));
        if (answer != QMessageBox::Yes) {
            return;
        }
        for (const std::string& other : others) {
            m_map.setShortcut(other, "");
        }
    }
    m_map.setShortcut(id.toStdString(), shortcut);
    refreshShortcuts();
    applyFilter();
}

void HotkeyPage::clearSelected() {
    const QString id = selectedId();
    if (!id.isEmpty()) {
        m_map.setShortcut(id.toStdString(), "");
        refreshShortcuts();
    }
}

void HotkeyPage::resetSelected() {
    const QString id = selectedId();
    if (!id.isEmpty()) {
        m_map.resetToDefault(id.toStdString());
        refreshShortcuts();
    }
}

void HotkeyPage::resetAll() {
    m_map.resetAllToDefaults();
    refreshShortcuts();
}

void HotkeyPage::importFile() {
    const QString path = QFileDialog::getOpenFileName(this, tr("Import Hotkeys"), QString(),
                                                      tr("Hotkey files (*.json);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    QString report;
    if (importFrom(path, report)) {
        QMessageBox::information(this, tr("Import Hotkeys"), report);
    } else {
        QMessageBox::warning(this, tr("Import Hotkeys"), report);
    }
}

bool HotkeyPage::importFrom(const QString& path, QString& report) {
    std::string error;
    std::vector<std::string> ignored;
    input::HotkeyMap imported = m_map;
    if (!imported.load(toPath(path), error, &ignored)) {
        report = tr("The hotkeys could not be imported: %1").arg(QString::fromStdString(error));
        return false;
    }
    // Said in so many words (QA 2026-10: an import that changed nothing looked like no import).
    int changed = 0;
    for (const std::string& id : m_map.actionIds()) {
        changed += imported.shortcut(id) != m_map.shortcut(id) ? 1 : 0;
    }
    m_map = imported;
    refreshShortcuts();
    applyFilter();
    const QString file = QFileInfo(path).fileName();
    report = changed > 0
                 ? tr("Imported the hotkeys from %1: %n shortcut(s) changed.", nullptr, changed).arg(file)
                 : tr("Imported the hotkeys from %1: every shortcut already matched the file.").arg(file);
    if (!ignored.empty()) {
        report +=
            QStringLiteral(" ") + tr("%n command(s) in the file do not exist in this version of Cré and were "
                                     "skipped.",
                                     nullptr, static_cast<int>(ignored.size()));
    }
    report += QStringLiteral(" ") + tr("Press OK to keep them, Cancel to go back.");
    return true;
}

void HotkeyPage::exportFile() {
    const QString path = QFileDialog::getSaveFileName(
        this, tr("Export Hotkeys"), QStringLiteral("cre-hotkeys.json"), tr("Hotkey files (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    // Confirmed as Import is (QA 2026-10: Export said nothing, so it looked as if it had not run).
    QString report;
    if (exportTo(path, report)) {
        QMessageBox::information(this, tr("Export Hotkeys"), report);
    } else {
        QMessageBox::warning(this, tr("Export Hotkeys"), report);
    }
}

bool HotkeyPage::exportTo(const QString& path, QString& report) const {
    std::string error;
    if (!m_map.save(toPath(path), error)) {
        report = tr("The hotkeys could not be exported: %1").arg(QString::fromStdString(error));
        return false;
    }
    //: %1 the file's name, %2 its folder
    report = tr("Exported the hotkeys to %1 in %2.")
                 .arg(QFileInfo(path).fileName(), QDir::toNativeSeparators(QFileInfo(path).absolutePath()));
    return true;
}

} // namespace cre::app
