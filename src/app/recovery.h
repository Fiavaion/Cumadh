#pragma once

// Sessions, autosave folders and crash recovery on disk (PRD M6 "Autosave + crash
// recovery"; ADR-028). Qt Core only: no widgets, so the headless crash and recovery tests
// (cumadh --crash-test, --recover-test) use it as the application does.
//
//   <data>/sessions/<session>.lock                 the running session (QLockFile: pid, host, app)
//   <data>/autosave/<session>/<scene>/scene.json   {"name": shown name, "source": the .cumadh or "",
//                                                   "sourceModified": the .cumadh's time then, in ms}
//   <data>/autosave/<session>/<scene>/autosave-<sequence>.cumadh   (000001, 000002, ...)
//
// Autosaves are numbered in their folder and ordered by that number, never by the clock: a
// clock set back (a time-zone or time-server correction) must not make the newest copy look
// the oldest (review F2).
//
// A session takes its marker when it starts and holds it. endCleanly() (a clean exit)
// deletes the session's autosave folder, and the folders of the copies it recovered, then
// unlocks, which removes the marker; a crash or a kill leaves both. findOrphans() at the
// next start treats every autosave folder whose session's marker is missing or stale (its
// process is gone, on this host) as orphaned, removes the stale marker, and returns the
// orphaned scenes as recovery candidates, newest first. An orphaned scene whose own file has
// been saved since its newest autosave (the file's time differs from the one scene.json
// recorded) is still offered, marked olderThanSource: the save may have been of the older
// file, made after the user chose Later, so the copy can hold work the file lacks (ADR-028
// amendment, M6 review). Such a marked copy is deleted without asking only once its newest
// autosave is more than kOlderCopyKeepDays old; an unmarked copy never is. Discard deletes a
// candidate; adopt() marks one recovered, to be deleted at this session's clean exit (a crash
// meanwhile offers it again); a candidate left alone (Later) is offered again at the next start.
//
// Two windows started together after a crash would both find the same orphans, and one could
// discard what the other had just opened. So findOrphans() claims each scene folder it
// returns (a QLockFile "claim.lock" in it) and leaves out the folders another running
// session holds; the claim is given up when the candidate is discarded and when the session
// ends, cleanly or not (TD-046).

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <map>
#include <memory>
#include <vector>

class QLockFile;

namespace cumadh::app {

struct RecoveryCandidate {
    QString folder;               // the orphaned scene folder
    QString file;                 // its newest autosave
    QStringList files;            // all its autosaves, newest first (file first): the older ones stand in
                                  // for a newest copy that a crash left unreadable (review F1)
    QString name;                 // the scene's shown name
    QString source;               // the scene's own .cumadh, or empty for an unsaved scene
    QDateTime when;               // the autosave's time (local)
    bool olderThanSource = false; // `source` was saved after this autosave (see above)
};

// How long a copy older than its saved file is kept before a start deletes it unasked.
constexpr int kOlderCopyKeepDays = 30;

class RecoverySession {
  public:
    // Starts a session under `dataDirectory` (dataDirectory(), or a test's profile): takes
    // its marker. active() says whether that worked; without it nothing is autosaved.
    explicit RecoverySession(const QString& dataDirectory);
    ~RecoverySession(); // keeps the marker and the autosaves unless endCleanly() ran
    RecoverySession(const RecoverySession&) = delete;
    RecoverySession& operator=(const RecoverySession&) = delete;

    bool active() const;
    // The folder the marker could not be created in, if it could not (empty otherwise):
    // nothing is autosaved, and the window says so once (review F4).
    QString markerFailure() const { return m_markerFailure; }
    QString id() const { return m_id; }
    QString dataDirectory() const { return m_data; }
    QString autosaveRoot() const;  // <data>/autosave
    QString sessionFolder() const; // <data>/autosave/<session>

    // The folder for a scene's autosaves (created), from its key (sceneKey).
    QString sceneFolder(const QString& key) const;

    // Orphaned scenes from sessions that did not end cleanly (see above), newest first,
    // without those another running session has claimed.
    std::vector<RecoveryCandidate> findOrphans();
    void discard(const RecoveryCandidate& candidate);
    void adopt(const RecoveryCandidate& candidate);

    // A clean exit (see above). Idempotent.
    void endCleanly();

  private:
    // Gives up this session's claim on `folder`, then deletes it.
    void discardFolder(const QString& folder);

    QString m_data;
    QString m_id;
    std::unique_ptr<QLockFile> m_marker;
    QString m_markerFailure;
    QStringList m_adopted;
    std::map<QString, std::unique_ptr<QLockFile>> m_claims; // by scene folder (see above)
    bool m_ended = false;
};

// The autosave folder name for a scene: the file's base name and a hash of its absolute
// path, or for a scene without a file its shown name ("sphere_2k", or "untitled" without a
// name), so the folder says which scene it holds.
QString sceneKey(const QString& sourcePath, const QString& sceneName = QString());
// `key`, or "<key>-2", "<key>-3" ... when a folder of that name is already in
// `sessionFolder` (an earlier scene's, still being removed): a number only on a clash (QA
// 2026-10: the first unsaved scene's folder was "sphere_2k-2").
QString freeSceneKey(const QString& sessionFolder, const QString& key);

// A new autosave's path in `folder`: the next sequence number after the folder's newest.
QString nextAutosavePath(const QString& folder);
// Writes the folder's scene.json, with `source`'s modification time now. False if it could
// not be written.
bool writeSceneInfo(const QString& folder, const QString& name, const QString& source);
// Deletes all but the newest `keep` autosaves in `folder`.
void pruneAutosaves(const QString& folder, int keep);
// Deletes `folder` and everything in it, then its parent if that is left empty.
void removeSceneFolder(const QString& folder);

} // namespace cumadh::app
