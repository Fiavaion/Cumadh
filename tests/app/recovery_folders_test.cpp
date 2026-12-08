// The autosave folders' rules (src/app/recovery.h; PRD M6 "Autosave + crash recovery";
// ADR-028): how autosaves are named and pruned, and which copies a later start offers.

#include "app/recovery.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QTimeZone>

#include <catch2/catch_test_macros.hpp>

namespace {

using cumadh::app::RecoveryCandidate;
using cumadh::app::RecoverySession;

// Creates `path` with a little content and the given modification time.
void touch(const QString& path, const QDateTime& modified) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write("cumadh") == 6);
    // QFile buffers the write; on POSIX the flush at close() would reset the time set below.
    REQUIRE(file.flush());
    REQUIRE(file.setFileTime(modified, QFileDevice::FileModificationTime));
}

// Sets an existing file's modification time (a save of it, as far as recovery can tell).
void setModified(const QString& path, const QDateTime& modified) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadWrite));
    REQUIRE(file.setFileTime(modified, QFileDevice::FileModificationTime));
}

QStringList autosaves(const QString& folder) {
    return QDir(folder).entryList({QStringLiteral("autosave-*.cumadh")}, QDir::Files, QDir::Name);
}

// A scene folder of a session that crashed (no marker), under `session`'s data folder.
QString orphanFolder(const RecoverySession& session, const QString& scene) {
    const QString folder = session.autosaveRoot() + QStringLiteral("/20200101-000000-000-1/") + scene;
    REQUIRE(QDir().mkpath(folder));
    return folder;
}

// Yesterday, not a fixed date: recovery deletes some copies once they are a month old by the
// real clock, so tests written around 2026-10-09 began to fail a month later.
const QDateTime kNoon(QDate::currentDate().addDays(-1), QTime(12, 0), QTimeZone::UTC);

} // namespace

// QA 2026-10: an imported, unsaved "sphere_2k" autosaved into "untitled-2", then into
// "sphere_2k-2" on the first save of the session.
TEST_CASE("An unsaved scene's autosave folder is named after the scene", "[app][recovery]") {
    using cumadh::app::sceneKey;
    CHECK(sceneKey(QString(), QStringLiteral("sphere_2k")) == QStringLiteral("sphere_2k"));
    CHECK(sceneKey(QString(), QStringLiteral("head (recovered)")) == QStringLiteral("head__recovered_"));
    CHECK(sceneKey(QString()) == QStringLiteral("untitled"));
    CHECK(sceneKey(QString(), QStringLiteral("  ")) == QStringLiteral("untitled"));
    // A saved scene: its file's name and a hash of its path, whatever its shown name.
    const QString saved = sceneKey(QStringLiteral("C:/work/head.cumadh"), QStringLiteral("other"));
    CHECK(saved.startsWith(QStringLiteral("head-")));
    CHECK(saved.size() == QStringLiteral("head-").size() + 8);
}

TEST_CASE("A scene's autosave folder takes a number only when the name is taken", "[app][recovery]") {
    QTemporaryDir session;
    REQUIRE(session.isValid());
    using cumadh::app::freeSceneKey;
    CHECK(freeSceneKey(session.path(), QStringLiteral("sphere_2k")) == QStringLiteral("sphere_2k"));
    REQUIRE(QDir(session.path()).mkdir(QStringLiteral("sphere_2k"))); // an earlier scene's, still there
    CHECK(freeSceneKey(session.path(), QStringLiteral("sphere_2k")) == QStringLiteral("sphere_2k-2"));
    REQUIRE(QDir(session.path()).mkdir(QStringLiteral("sphere_2k-2")));
    CHECK(freeSceneKey(session.path(), QStringLiteral("sphere_2k")) == QStringLiteral("sphere_2k-3"));
    CHECK(freeSceneKey(session.path(), QStringLiteral("head")) == QStringLiteral("head"));
}

TEST_CASE("Autosaves are numbered in their folder, whatever the clock says", "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString folder = dir.path();

    const QString first = cumadh::app::nextAutosavePath(folder);
    CHECK(QFileInfo(first).fileName() == QStringLiteral("autosave-000001.cumadh"));
    touch(first, kNoon);
    // The clock was set back an hour before the next one (review F2): the number still goes up.
    const QString second = cumadh::app::nextAutosavePath(folder);
    CHECK(QFileInfo(second).fileName() == QStringLiteral("autosave-000002.cumadh"));
    touch(second, kNoon.addSecs(-3600));
    const QString third = cumadh::app::nextAutosavePath(folder);
    touch(third, kNoon.addSecs(-3500));

    // Pruning keeps the highest numbers, not the newest times.
    cumadh::app::pruneAutosaves(folder, 2);
    CHECK(autosaves(folder) ==
          QStringList{QStringLiteral("autosave-000002.cumadh"), QStringLiteral("autosave-000003.cumadh")});
}

TEST_CASE("Autosave numbers are compared as numbers past six digits", "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString folder = dir.path();
    touch(QDir(folder).filePath(QStringLiteral("autosave-999999.cumadh")), kNoon);
    touch(QDir(folder).filePath(QStringLiteral("autosave-1000000.cumadh")), kNoon);
    touch(QDir(folder).filePath(QStringLiteral("autosave-unnumbered.cumadh")), kNoon);
    CHECK(QFileInfo(cumadh::app::nextAutosavePath(folder)).fileName() ==
          QStringLiteral("autosave-1000001.cumadh"));
    cumadh::app::pruneAutosaves(folder, 1);
    CHECK(autosaves(folder) == QStringList{QStringLiteral("autosave-1000000.cumadh")});
}

TEST_CASE("A later start offers the highest-numbered autosave, whatever its time", "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    RecoverySession session(dir.path());
    REQUIRE(session.active());
    const QString folder = orphanFolder(session, QStringLiteral("untitled-1"));
    REQUIRE(cumadh::app::writeSceneInfo(folder, QStringLiteral("head"), QString()));
    touch(QDir(folder).filePath(QStringLiteral("autosave-000001.cumadh")), kNoon);
    touch(QDir(folder).filePath(QStringLiteral("autosave-000002.cumadh")),
          kNoon.addSecs(-3600)); // clock set back

    const std::vector<RecoveryCandidate> candidates = session.findOrphans();
    REQUIRE(candidates.size() == 1);
    CHECK(candidates.front().name == QStringLiteral("head"));
    CHECK(QFileInfo(candidates.front().file).fileName() == QStringLiteral("autosave-000002.cumadh"));
    // Every copy, newest first: an older one stands in if the newest does not open (review F1).
    CHECK(candidates.front().files ==
          QStringList{QDir(folder).filePath(QStringLiteral("autosave-000002.cumadh")),
                      QDir(folder).filePath(QStringLiteral("autosave-000001.cumadh"))});
    session.endCleanly(); // releases the marker, so the temporary folder can go
}

TEST_CASE("An orphaned scene is marked older than its file only if the file was saved since, not if the "
          "clock went back",
          "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    RecoverySession session(dir.path());
    REQUIRE(session.active());

    // Its file was last saved at noon; the clock was then set back and the autosave written
    // "before" noon. The file is untouched since: the copy is newer work, offered unmarked.
    const QString kept = QDir(dir.path()).filePath(QStringLiteral("kept.cumadh"));
    touch(kept, kNoon);
    const QString keptFolder = orphanFolder(session, QStringLiteral("kept"));
    REQUIRE(cumadh::app::writeSceneInfo(keptFolder, QStringLiteral("kept"), kept));
    touch(QDir(keptFolder).filePath(QStringLiteral("autosave-000001.cumadh")), kNoon.addSecs(-1800));

    // Its file was saved again after the autosave: still offered, marked older than the file.
    const QString saved = QDir(dir.path()).filePath(QStringLiteral("saved.cumadh"));
    touch(saved, kNoon);
    const QString savedFolder = orphanFolder(session, QStringLiteral("saved"));
    REQUIRE(cumadh::app::writeSceneInfo(savedFolder, QStringLiteral("saved"), saved));
    touch(QDir(savedFolder).filePath(QStringLiteral("autosave-000001.cumadh")), kNoon.addSecs(60));
    setModified(saved, kNoon.addSecs(120));

    const std::vector<RecoveryCandidate> candidates = session.findOrphans();
    REQUIRE(candidates.size() == 2);
    CHECK(candidates[0].name == QStringLiteral("saved")); // newest first
    CHECK(candidates[0].olderThanSource);
    CHECK(candidates[1].name == QStringLiteral("kept"));
    CHECK_FALSE(candidates[1].olderThanSource);
    CHECK(QFileInfo::exists(savedFolder));
    session.endCleanly();
}

TEST_CASE(
    "Later, then the older file opened and saved: the copy from the crash is still offered, never deleted "
    "unasked",
    "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    RecoverySession session(dir.path());
    REQUIRE(session.active());

    // A session crashed with unsaved work on head.cumadh autosaved.
    const QString file = QDir(dir.path()).filePath(QStringLiteral("head.cumadh"));
    touch(file, kNoon);
    const QString folder = orphanFolder(session, QStringLiteral("head"));
    REQUIRE(cumadh::app::writeSceneInfo(folder, QStringLiteral("head"), file));
    touch(QDir(folder).filePath(QStringLiteral("autosave-000001.cumadh")), kNoon.addSecs(600));

    // The next start offers it; the user chooses Later (nothing is deleted).
    std::vector<RecoveryCandidate> candidates = session.findOrphans();
    REQUIRE(candidates.size() == 1);
    CHECK_FALSE(candidates.front().olderThanSource);

    // They open the older head.cumadh and save it, then start again: the copy, which may hold
    // the work the crash cost, is offered again, marked, and its files are still there.
    setModified(file, kNoon.addSecs(3600));
    candidates = session.findOrphans();
    REQUIRE(candidates.size() == 1);
    CHECK(candidates.front().olderThanSource);
    CHECK(QFileInfo::exists(candidates.front().file));

    // Discarding it deletes that copy alone.
    const QString other = orphanFolder(session, QStringLiteral("untitled-1"));
    REQUIRE(cumadh::app::writeSceneInfo(other, QStringLiteral("sketch"), QString()));
    touch(QDir(other).filePath(QStringLiteral("autosave-000001.cumadh")), kNoon);
    session.discard(candidates.front());
    CHECK_FALSE(QFileInfo::exists(folder));
    CHECK(QFileInfo::exists(other));
    session.endCleanly();
}

TEST_CASE("Only a copy older than its saved file is deleted unasked, and only after a month",
          "[app][recovery]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    RecoverySession session(dir.path());
    REQUIRE(session.active());
    const QDateTime longAgo = QDateTime::currentDateTime().addDays(-(cumadh::app::kOlderCopyKeepDays + 1));

    // Older than its saved file and autosaved over a month ago: deleted at the start.
    const QString saved = QDir(dir.path()).filePath(QStringLiteral("saved.cumadh"));
    touch(saved, longAgo);
    const QString savedFolder = orphanFolder(session, QStringLiteral("saved"));
    REQUIRE(cumadh::app::writeSceneInfo(savedFolder, QStringLiteral("saved"), saved));
    touch(QDir(savedFolder).filePath(QStringLiteral("autosave-000001.cumadh")), longAgo.addSecs(60));
    setModified(saved, longAgo.addSecs(120));

    // A never-saved scene autosaved as long ago: kept and offered, however old.
    const QString untitled = orphanFolder(session, QStringLiteral("untitled-1"));
    REQUIRE(cumadh::app::writeSceneInfo(untitled, QStringLiteral("sketch"), QString()));
    touch(QDir(untitled).filePath(QStringLiteral("autosave-000001.cumadh")), longAgo);

    const std::vector<RecoveryCandidate> candidates = session.findOrphans();
    REQUIRE(candidates.size() == 1);
    CHECK(candidates.front().name == QStringLiteral("sketch"));
    CHECK_FALSE(QFileInfo::exists(savedFolder));
    CHECK(QFileInfo::exists(untitled));
    session.endCleanly();
}

// TD-046: two windows started together after a crash both found the same orphan; one could
// discard what the other had just opened.
TEST_CASE("An orphaned scene is offered to one running session at a time", "[app][recovery]") {
    QTemporaryDir data;
    REQUIRE(data.isValid());
    RecoverySession first(data.path());
    REQUIRE(first.active());
    const QString folder = orphanFolder(first, QStringLiteral("head"));
    touch(folder + QStringLiteral("/autosave-000001.cumadh"), kNoon);
    QThread::msleep(2); // a session's name has its start to the millisecond
    RecoverySession second(data.path());
    REQUIRE(second.active());

    // Asked twice, as the window does (is there anything, then the list): still the first's.
    REQUIRE(first.findOrphans().size() == 1);
    REQUIRE(first.findOrphans().size() == 1);
    CHECK(second.findOrphans().empty());
    CHECK(QFileInfo::exists(folder + QStringLiteral("/autosave-000001.cumadh")));

    SECTION("left for later, it is the next session's once the first has ended") {
        first.endCleanly();
        REQUIRE(second.findOrphans().size() == 1);
        CHECK(QFileInfo::exists(folder + QStringLiteral("/autosave-000001.cumadh")));
    }
    SECTION("discarded, it is gone for both") {
        first.discard(first.findOrphans().front());
        CHECK_FALSE(QFileInfo::exists(folder));
        CHECK(second.findOrphans().empty());
    }
    SECTION("recovered, it goes at the first's clean exit") {
        first.adopt(first.findOrphans().front());
        CHECK(second.findOrphans().empty());
        first.endCleanly();
        CHECK_FALSE(QFileInfo::exists(folder));
        CHECK(second.findOrphans().empty());
    }
    SECTION("a session that crashed while offering it leaves a claim the next start takes over") {
        // What a crash leaves: the claim file, naming a process that is gone. QLockFile reads
        // "pid\napp\nhost\n..." and takes a lock over when that process is not running on this
        // host. The host line is left empty, which QLockFile counts as this host: it compares
        // the line with its own machine name (the Windows computer name, all capitals on the work
        // desktop) exactly, and QSysInfo::machineHostName() gave it in mixed case there, so the
        // claim looked foreign and was never taken over (2026-12-03).
        first.endCleanly();
        QFile stale(folder + QStringLiteral("/claim.lock"));
        REQUIRE(stale.open(QIODevice::WriteOnly));
        stale.write("2147483646\ncumadh\n\n");
        stale.close();
        CHECK(second.findOrphans().size() == 1);
    }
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
