// The crash recovery prompt's Discard (src/app/recovery_dialog.h; PRD M6 "Autosave + crash
// recovery"; ADR-028): it deletes the selected copy only, and only after the user confirms.

#include "app/recovery_dialog.h"

#include <QAbstractButton>
#include <QDateTime>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>

#include <catch2/catch_test_macros.hpp>

#include <vector>

namespace {

using cumadh::app::RecoveryCandidate;
using cumadh::app::RecoveryDialog;

RecoveryCandidate candidate(const QString& name) {
    RecoveryCandidate copy;
    copy.folder = QStringLiteral("autosave/20200101-000000-000-1/") + name;
    copy.file = copy.folder + QStringLiteral("/autosave-000001.cumadh");
    copy.files = {copy.file};
    copy.name = name;
    copy.when = QDateTime(QDate(2026, 10, 9), QTime(12, 0));
    return copy;
}

QStringList names(const std::vector<RecoveryCandidate>& candidates) {
    QStringList result;
    for (const RecoveryCandidate& copy : candidates) {
        result << copy.name;
    }
    return result;
}

} // namespace

TEST_CASE("Recovery Discard deletes the selected copy only, after the user confirms", "[app][recovery]") {
    RecoveryDialog dialog({candidate(QStringLiteral("head")), candidate(QStringLiteral("torso")),
                           candidate(QStringLiteral("hand"))},
                          nullptr);
    QStringList asked;
    bool answer = false;
    dialog.setConfirmation([&](const RecoveryCandidate& copy) {
        asked << copy.name;
        return answer;
    });
    QStringList discarded;
    QObject::connect(&dialog, &RecoveryDialog::discarded,
                     [&](const RecoveryCandidate& copy) { discarded << copy.folder; });
    auto* list = dialog.findChild<QListWidget*>(QStringLiteral("recovery.list"));
    REQUIRE(list != nullptr);
    list->setCurrentRow(1);

    // Cancel: nothing deleted, every copy still listed.
    dialog.discardSelected();
    CHECK(asked == QStringList{QStringLiteral("torso")});
    CHECK(discarded.isEmpty());
    CHECK(names(dialog.candidates()) ==
          QStringList{QStringLiteral("head"), QStringLiteral("torso"), QStringLiteral("hand")});

    // Confirmed: that copy alone; the dialog stays open on the others.
    answer = true;
    dialog.discardSelected();
    CHECK(discarded == QStringList{candidate(QStringLiteral("torso")).folder});
    CHECK(names(dialog.candidates()) == QStringList{QStringLiteral("head"), QStringLiteral("hand")});
    CHECK(list->count() == 2);
    CHECK(dialog.result() != QDialog::Accepted);
    CHECK(dialog.selected().name == QStringLiteral("hand")); // the next one along is selected

    // The last copies one by one; the dialog closes when none is left.
    dialog.discardSelected();
    dialog.discardSelected();
    CHECK(discarded.size() == 3);
    CHECK(dialog.candidates().empty());
    CHECK(dialog.result() == QDialog::Accepted);
}

TEST_CASE("Recovery Discard's question names the copy and defaults to keeping it", "[app][recovery]") {
    const std::unique_ptr<QMessageBox> box =
        cumadh::app::makeDiscardConfirmation(candidate(QStringLiteral("head")), nullptr);
    CHECK(box->text().contains(QStringLiteral("head")));
    CHECK(box->icon() == QMessageBox::Warning);
    CHECK_FALSE(box->accessibleName().isEmpty());
    QAbstractButton* cancel = box->button(QMessageBox::Cancel);
    QAbstractButton* remove = box->button(QMessageBox::Yes);
    REQUIRE(cancel != nullptr);
    REQUIRE(remove != nullptr);
    CHECK(static_cast<QAbstractButton*>(box->defaultButton()) == cancel);
    CHECK(box->escapeButton() == cancel);
    CHECK_FALSE(remove->text().isEmpty());
    CHECK_FALSE(cancel->text().isEmpty());
}
