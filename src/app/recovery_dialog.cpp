#include "app/recovery_dialog.h"

#include "app/widget_keys.h"

#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

namespace cre::app {

RecoveryDialog::RecoveryDialog(std::vector<RecoveryCandidate> candidates, QWidget* parent)
    : QDialog(parent), m_candidates(std::move(candidates)) {
    setObjectName(QStringLiteral("dialog.recovery"));
    setWindowTitle(tr("Recover Unsaved Work"));
    setAccessibleName(windowTitle());
    setModal(false);

    auto* intro = new QLabel(this);
    intro->setWordWrap(true);
    intro->setText(m_candidates.size() == 1
                       ? tr("Cré did not close properly last time. An autosaved copy of your work is "
                            "available.")
                       : tr("Cré did not close properly last time. Autosaved copies of your work are "
                            "available."));
    makeKeyboardReadable(intro);

    auto* listLabel = new QLabel(tr("Autosaved &copies:"), this);
    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("recovery.list"));
    m_list->setAccessibleName(tr("Autosaved copies"));
    listLabel->setBuddy(m_list);
    for (const RecoveryCandidate& candidate : m_candidates) {
        //: An autosaved copy in the list: %1 the scene's name, %2 the date and time it was saved
        const QString text =
            tr("%1, autosaved %2")
                .arg(candidate.name, QLocale().toString(candidate.when, QLocale::ShortFormat));
        auto* item = new QListWidgetItem(text, m_list);
        item->setToolTip(candidate.source.isEmpty() ? tr("A scene that was never saved")
                                                    : tr("Its project file: %1").arg(candidate.source));
    }
    m_list->setCurrentRow(0);

    auto* note = new QLabel(tr("Recover opens the copy as a new, unsaved scene; your project files are not "
                               "changed until you save. Later keeps the copies for the next start."),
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
    discard->setToolTip(tr("Delete every copy listed"));
    later->setToolTip(tr("Keep the copies and ask again at the next start"));
    recover->setDefault(true);
    connect(recover, &QPushButton::clicked, this, [this] { choose(Choice::Recover); });
    connect(discard, &QPushButton::clicked, this, [this] { choose(Choice::Discard); });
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

const RecoveryCandidate& RecoveryDialog::selected() const {
    const int row = m_list->currentRow();
    return m_candidates[row >= 0 && static_cast<std::size_t>(row) < m_candidates.size() ? row : 0];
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

} // namespace cre::app
