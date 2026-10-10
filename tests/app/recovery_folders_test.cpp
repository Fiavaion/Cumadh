// The autosave folders' rules (src/app/recovery.h; PRD M6 "Autosave + crash recovery";
// ADR-028): how autosaves are named and pruned, and which copies a later start offers.

#include "app/recovery.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTimeZone>

#include <catch2/catch_test_macros.hpp>

namespace {

using cre::app::RecoveryCandidate;
using cre::app::RecoverySession;

// Creates `path` with a little content and the given modification time.
void touch(const QString& path, const QDateTime& modified) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write("cre") == 3);
    REQUIRE(file.setFileTime(modified, QFileDevice::FileModificationTime));
}

QStringList autosaves(const QString& folder) {
    return QDir(folder).entryList({QStringLiteral("autosave-*.cre")}, QDir::Files, QDir::Name);
}

// A scene folder of a session that crashed (no marker), under `session`'s data folder.
QString orphanFolder(const RecoverySession& session, const QString& scene) {
    const QString folder = session.autosaveRoot() + QStringLiteral("/20200101-000000-000-1/") + scene;
    REQUIRE(QDir().mkpath(folder));
    return folder;
}

const QDateTime kNoon(QDate(2026, 10, 9), QTime(12, 0), QTimeZone::UTC);

} // namespace

TEST_CASE("Autosaves are numbered in their folder, whatever the clock says", "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString folder = dir.path();

    const QString first = cre::app::nextAutosavePath(folder);
    CHECK(QFileInfo(first).fileName() == QStringLiteral("autosave-000001.cre"));
    touch(first, kNoon);
    // The clock was set back an hour before the next one (review F2): the number still goes up.
    const QString second = cre::app::nextAutosavePath(folder);
    CHECK(QFileInfo(second).fileName() == QStringLiteral("autosave-000002.cre"));
    touch(second, kNoon.addSecs(-3600));
    const QString third = cre::app::nextAutosavePath(folder);
    touch(third, kNoon.addSecs(-3500));

    // Pruning keeps the highest numbers, not the newest times.
    cre::app::pruneAutosaves(folder, 2);
    CHECK(autosaves(folder) ==
          QStringList{QStringLiteral("autosave-000002.cre"), QStringLiteral("autosave-000003.cre")});
}

TEST_CASE("Autosave numbers are compared as numbers past six digits", "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString folder = dir.path();
    touch(QDir(folder).filePath(QStringLiteral("autosave-999999.cre")), kNoon);
    touch(QDir(folder).filePath(QStringLiteral("autosave-1000000.cre")), kNoon);
    touch(QDir(folder).filePath(QStringLiteral("autosave-unnumbered.cre")), kNoon);
    CHECK(QFileInfo(cre::app::nextAutosavePath(folder)).fileName() == QStringLiteral("autosave-1000001.cre"));
    cre::app::pruneAutosaves(folder, 1);
    CHECK(autosaves(folder) == QStringList{QStringLiteral("autosave-1000000.cre")});
}

TEST_CASE("A later start offers the highest-numbered autosave, whatever its time", "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    RecoverySession session(dir.path());
    REQUIRE(session.active());
    const QString folder = orphanFolder(session, QStringLiteral("untitled-1"));
    REQUIRE(cre::app::writeSceneInfo(folder, QStringLiteral("head"), QString()));
    touch(QDir(folder).filePath(QStringLiteral("autosave-000001.cre")), kNoon);
    touch(QDir(folder).filePath(QStringLiteral("autosave-000002.cre")),
          kNoon.addSecs(-3600)); // clock set back

    const std::vector<RecoveryCandidate> candidates = session.findOrphans();
    REQUIRE(candidates.size() == 1);
    CHECK(candidates.front().name == QStringLiteral("head"));
    CHECK(QFileInfo(candidates.front().file).fileName() == QStringLiteral("autosave-000002.cre"));
    // Every copy, newest first: an older one stands in if the newest does not open (review F1).
    CHECK(candidates.front().files ==
          QStringList{QDir(folder).filePath(QStringLiteral("autosave-000002.cre")),
                      QDir(folder).filePath(QStringLiteral("autosave-000001.cre"))});
    session.endCleanly(); // releases the marker, so the temporary folder can go
}

TEST_CASE("An orphaned scene is dropped only if its file was saved since, not if the clock went back",
          "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    RecoverySession session(dir.path());
    REQUIRE(session.active());

    // Its file was last saved at noon; the clock was then set back and the autosave written
    // "before" noon. The file is untouched since: the copy is newer work and is offered.
    const QString kept = QDir(dir.path()).filePath(QStringLiteral("kept.cre"));
    touch(kept, kNoon);
    const QString keptFolder = orphanFolder(session, QStringLiteral("kept"));
    REQUIRE(cre::app::writeSceneInfo(keptFolder, QStringLiteral("kept"), kept));
    touch(QDir(keptFolder).filePath(QStringLiteral("autosave-000001.cre")), kNoon.addSecs(-1800));

    // Its file was saved again (by another session) after the autosave: nothing to recover.
    const QString saved = QDir(dir.path()).filePath(QStringLiteral("saved.cre"));
    touch(saved, kNoon);
    const QString savedFolder = orphanFolder(session, QStringLiteral("saved"));
    REQUIRE(cre::app::writeSceneInfo(savedFolder, QStringLiteral("saved"), saved));
    touch(QDir(savedFolder).filePath(QStringLiteral("autosave-000001.cre")), kNoon.addSecs(60));
    {
        QFile file(saved);
        REQUIRE(file.open(QIODevice::ReadWrite));
        REQUIRE(file.setFileTime(kNoon.addSecs(120), QFileDevice::FileModificationTime));
    }

    const std::vector<RecoveryCandidate> candidates = session.findOrphans();
    REQUIRE(candidates.size() == 1);
    CHECK(candidates.front().name == QStringLiteral("kept"));
    CHECK_FALSE(QFileInfo::exists(savedFolder));
    session.endCleanly();
}

TEST_CASE("A session that cannot take its marker is inactive and says where", "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    // A file where the sessions folder should be: the marker cannot be created (review F4).
    touch(QDir(dir.path()).filePath(QStringLiteral("sessions")), kNoon);
    RecoverySession blocked(dir.path());
    CHECK_FALSE(blocked.active());
    CHECK(blocked.markerFailure() ==
          QDir::toNativeSeparators(QDir(dir.path()).filePath(QStringLiteral("sessions"))));

    QTemporaryDir fine;
    REQUIRE(fine.isValid());
    RecoverySession session(fine.path());
    CHECK(session.active());
    CHECK(session.markerFailure().isEmpty());
    session.endCleanly();
}
