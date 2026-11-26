#include "app/recovery_dialog.h"

#include "app/widget_keys.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace cumadh::app {

namespace {

QString autosaveTime(const RecoveryCandidate& candidate) {
    return QLocale().toString(candidate.when, QLocale::ShortFormat);
}

} // namespace

RecoveryDialog::RecoveryDialog(std::vector<RecoveryCandidate> candidates, QWidget* parent)
    : QDialog(parent), m_candidates(std::move(candidates)),
      m_confirm([this](const RecoveryCandidate& candidate) {
          const std::unique_ptr<QMessageBox> box = makeDiscardConfirmation(candidate, this);
          return box->exec() == QMessageBox::Yes;
      }) {
    setObjectName(QStringLiteral("dialog.recovery"));
    setWindowTitle(tr("Recover Unsaved Work"));
    setAccessibleName(windowTitle());
    setModal(false);

    auto* intro = new QLabel(this);
    intro->setWordWrap(true);
    intro->setText(m_candidates.size() == 1
                       ? tr("Cumadh did not close properly last time. An autosaved copy of your work is "
                            "available.")
                       : tr("Cumadh did not close properly last time. Autosaved copies of your work are "
                            "available."));
    makeKeyboardReadable(intro);

    auto* listLabel = new QLabel(tr("Autosaved &copies:"), this);
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("recovery.list"));
    m_list->setAccessibleName(tr("Autosaved copies"));
    listLabel->setBuddy(m_list);
    for (const RecoveryCandidate& candidate : m_candidates) {
        //: An autosaved copy in the list: %1 the scene's name, %2 the date and time it was saved
        const QString text = candidate.olderThanSource
                                 //: As "%1, autosaved %2", for a copy whose project file was saved after it
                                 ? tr("%1, autosaved %2 (older than your saved file)")
                                       .arg(candidate.name, autosaveTime(candidate))
                                 : tr("%1, autosaved %2").arg(candidate.name, autosaveTime(candidate));
        auto* item = new QListWidgetItem(text, m_list);
        if (candidate.source.isEmpty()) {
            item->setToolTip(tr("A scene that was never saved"));
        } else if (candidate.olderThanSource) {
            //: %1 a file path
            item->setToolTip(tr("Its project file %1 was saved after this copy. Recover it only if that "
                                "save did not keep your latest work.")
                                 .arg(candidate.source));
        } else {
            item->setToolTip(tr("Its project file: %1").arg(candidate.source));
        }
    }
    m_list->setCurrentRow(0);

    auto* note = new QLabel(tr("Recover opens the copy as a new, unsaved scene; your project files are not "
                               "changed until you save. Discard deletes the selected copy. Later keeps "
                               "the copies for the next start."),
                            this);
    note->setWordWrap(true);
    makeKeyboardReadable(note);

    auto* buttons = new QDialogButtonBox(this);
    QPushButton* recover = buttons->addButton(tr("&Recover"), QDialogButtonBox::AcceptRole);
    QPushButton* discard = buttons->addButton(tr("&Discard"), QDialogButtonBox::DestructiveRole);
    QPushButton* later = buttons->addButton(tr("&Later"), QDialogButtonBox::RejectRole);
    recover->setObjectName(QStringLiteral("recovery.recover"));
    discard->setObjectName(QStringLiteral("recovery.discard"));
    later->setObjectName(QStringLiteral("recovery.later"));
    recover->setToolTip(tr("Open the selected copy as an unsaved scene"));
    discard->setToolTip(tr("Delete the selected copy (you are asked first)"));
    later->setToolTip(tr("Keep the copies and ask again at the next start"));
    recover->setDefault(true);
    connect(recover, &QPushButton::clicked, this, [this] { choose(Choice::Recover); });
    connect(discard, &QPushButton::clicked, this, &RecoveryDialog::discardSelected);
    connect(later, &QPushButton::clicked, this, [this] { choose(Choice::Later); });
    connect(m_list, &QListWidget::itemActivated, this, [this] { choose(Choice::Recover); });

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(listLabel);
    layout->addWidget(m_list, 1);
    layout->addWidget(note);
    layout->addWidget(buttons);
    keepKeysForWidgets(this);
    m_list->setFocus();
    resize(480, 300);
}

int RecoveryDialog::selectedRow() const {
    const int row = m_list->currentRow();
    return row >= 0 && static_cast<std::size_t>(row) < m_candidates.size() ? row : 0;
}

const RecoveryCandidate& RecoveryDialog::selected() const { return m_candidates[selectedRow()]; }

void RecoveryDialog::setConfirmation(std::function<bool(const RecoveryCandidate&)> confirm) {
    m_confirm = std::move(confirm);
}

void RecoveryDialog::discardSelected() {
    if (m_done || m_candidates.empty()) {
        return;
    }
    const int row = selectedRow();
    if (!m_confirm(m_candidates[row])) {
        return;
    }
    const RecoveryCandidate candidate = m_candidates[row];
    m_candidates.erase(m_candidates.begin() + row);
    delete m_list->takeItem(row);
    emit discarded(candidate);
    if (m_candidates.empty()) {
        m_done = true;
        accept();
        return;
    }
    m_list->setCurrentRow(std::min(row, static_cast<int>(m_candidates.size()) - 1));
    m_list->setFocus();
}

void RecoveryDialog::choose(Choice choice) {
    if (m_done) {
        return;
    }
    m_done = true;
    emit chosen(choice);
    if (choice == Choice::Later) {
        QDialog::reject();
    } else {
        accept();
    }
}

void RecoveryDialog::reject() { choose(Choice::Later); }

std::unique_ptr<QMessageBox> makeDiscardConfirmation(const RecoveryCandidate& candidate, QWidget* parent) {
    auto box = std::make_unique<QMessageBox>(parent);
    box->setObjectName(QStringLiteral("recovery.confirmDiscard"));
    box->setIcon(QMessageBox::Warning);
    // macOS shows no title on a message box and windowTitle() comes back empty there: the
    // accessible name is the title's text itself.
    const QString title = RecoveryDialog::tr("Discard Autosaved Copy");
    box->setWindowTitle(title);
    box->setAccessibleName(title);
    //: %1 the scene's name, %2 the date and time it was autosaved
    box->setText(RecoveryDialog::tr("Delete the autosaved copy of %1 from %2? This cannot be undone.")
                     .arg(candidate.name, autosaveTime(candidate)));
    box->setStandardButtons(QMessageBox::Yes | QMessageBox::Cancel);
    box->button(QMessageBox::Yes)->setText(RecoveryDialog::tr("&Delete Copy"));
    box->button(QMessageBox::Cancel)->setText(RecoveryDialog::tr("Cancel"));
    box->setDefaultButton(QMessageBox::Cancel); // keeping the copy is the safe answer
    box->setEscapeButton(QMessageBox::Cancel);
    return box;
}

} // namespace cumadh::app
