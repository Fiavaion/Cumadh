#include "app/recovery.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimeZone>

#include <spdlog/spdlog.h>

#include <algorithm>

namespace cumadh::app {

namespace {

const QString kSceneInfo = QStringLiteral("scene.json");
const QString kAutosaveFilter = QStringLiteral("autosave-*.cumadh");
const QString kSourceModified = QStringLiteral("sourceModified");

// A session's claim on an orphaned scene folder while it offers it (recovery.h).
const QString kClaimFile = QStringLiteral("claim.lock");

QString sessionsFolder(const QString& data) { return data + QStringLiteral("/sessions"); }

QString markerPath(const QString& data, const QString& session) {
    return sessionsFolder(data) + QStringLiteral("/") + session + QStringLiteral(".lock");
}

// Whether the session `id` is over without having ended cleanly: its marker is missing, or
// stale (QLockFile: the process that took it is gone, on this host), in which case the
// marker is removed now. A marker that cannot be checked counts as live: never take a
// running session's autosaves.
bool sessionIsOver(const QString& data, const QString& id) {
    const QString path = markerPath(data, id);
    if (!QFileInfo::exists(path)) {
        return true;
    }
    QLockFile marker(path);
    marker.setStaleLockTime(0); // stale only when its process is gone, never by age
    if (marker.tryLock(0)) {
        marker.unlock(); // removes it
        spdlog::warn("Session {} did not end cleanly (its process is gone)", id.toStdString());
        return true;
    }
    return false;
}

// An autosave's sequence number, from its name ("autosave-000042.cumadh"), or -1 for a name
// without one.
qint64 sequenceOf(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^autosave-(\\d{1,15})\\.cumadh$"));
    const QRegularExpressionMatch match = pattern.match(name);
    return match.hasMatch() ? match.captured(1).toLongLong() : -1;
}

// The folder's autosaves, oldest first: by sequence number, never by the clock, which can
// step backwards (review F2); names without a number first, by name.
QStringList autosavesIn(const QString& folder) {
    QStringList files = QDir(folder).entryList({kAutosaveFilter}, QDir::Files, QDir::Name);
    std::stable_sort(files.begin(), files.end(),
                     [](const QString& a, const QString& b) { return sequenceOf(a) < sequenceOf(b); });
    return files;
}

// A file's modification time in milliseconds since the epoch, or -1 if it has none.
qint64 modifiedMs(const QString& path) {
    const QDateTime modified = QFileInfo(path).lastModified(QTimeZone::UTC);
    return modified.isValid() ? modified.toMSecsSinceEpoch() : -1;
}

uint32_t fnv1a(const QByteArray& bytes) {
    uint32_t hash = 2166136261u;
    for (const char c : bytes) {
        hash ^= static_cast<uint8_t>(c);
        hash *= 16777619u;
    }
    return hash;
}

} // namespace

RecoverySession::RecoverySession(const QString& dataDirectory)
    : m_data(QDir(dataDirectory).absolutePath()),
      m_id(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz")) +
           QStringLiteral("-") + QString::number(QCoreApplication::applicationPid())) {
    QDir().mkpath(sessionsFolder(m_data));
    m_marker = std::make_unique<QLockFile>(markerPath(m_data, m_id));
    m_marker->setStaleLockTime(0);
    if (!m_marker->tryLock(0)) {
        spdlog::error("The session marker {} could not be created; autosave is off",
                      markerPath(m_data, m_id).toStdString());
        m_marker.reset();
        m_markerFailure = QDir::toNativeSeparators(sessionsFolder(m_data));
    }
}

RecoverySession::~RecoverySession() {
    if (m_marker != nullptr && !m_ended) {
        // Not a clean exit: leave the marker on disk for the next start, as a crash would.
        // QLockFile's destructor would remove it, so the object is let go (the process is
        // ending; the OS closes its handle).
        static_cast<void>(m_marker.release());
    }
}

bool RecoverySession::active() const { return m_marker != nullptr && !m_ended; }

QString RecoverySession::autosaveRoot() const { return m_data + QStringLiteral("/autosave"); }

QString RecoverySession::sessionFolder() const { return autosaveRoot() + QStringLiteral("/") + m_id; }

QString RecoverySession::sceneFolder(const QString& key) const {
    const QString folder = sessionFolder() + QStringLiteral("/") + key;
    QDir().mkpath(folder);
    return folder;
}

std::vector<RecoveryCandidate> RecoverySession::findOrphans() {
    std::vector<RecoveryCandidate> candidates;
    const QDir root(autosaveRoot());
    for (const QString& session : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (session == m_id || !sessionIsOver(m_data, session)) {
            continue;
        }
        const QString sessionPath = root.filePath(session);
        for (const QString& scene :
             QDir(sessionPath).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const QString folder = QDir(sessionPath).filePath(scene);
            if (!m_claims.contains(folder)) {
                auto claim = std::make_unique<QLockFile>(QDir(folder).filePath(kClaimFile));
                claim->setStaleLockTime(0); // stale only when its process is gone
                if (!claim->tryLock(0)) {
                    continue; // another running session is offering this one
                }
                m_claims.emplace(folder, std::move(claim));
            }
            const QStringList files = autosavesIn(folder);
            if (files.isEmpty()) {
                discardFolder(folder);
                continue;
            }
            RecoveryCandidate candidate;
            candidate.folder = folder;
            for (auto it = files.crbegin(); it != files.crend(); ++it) {
                candidate.files << QDir(folder).filePath(*it);
            }
            candidate.file = candidate.files.front();
            candidate.when = QFileInfo(candidate.file).lastModified();
            qint64 sourceModified = -1;
            QFile info(QDir(folder).filePath(kSceneInfo));
            if (info.open(QIODevice::ReadOnly) && info.size() < (1 << 16)) {
                const QJsonObject object = QJsonDocument::fromJson(info.readAll()).object();
                candidate.name = object.value(QStringLiteral("name")).toString();
                candidate.source = object.value(QStringLiteral("source")).toString();
                sourceModified = static_cast<qint64>(object.value(kSourceModified).toDouble(-1.0));
            }
            info.close();
            if (candidate.name.isEmpty()) {
                candidate.name = scene;
            }
            // Saved since its last autosave (by another session: this one's Save deletes its
            // autosaves). Still offered, marked: that save may have been of the older file (the
            // user chose Later, then opened and saved it), so the copy can hold the work a crash
            // cost; only the user deletes it, or a start once it is a month old (see recovery.h).
            // The file's time is compared with the time it had when the autosave was written,
            // not with the autosave's, since the clock may have been set back meanwhile (review
            // F2). A scene.json without that time falls back to comparing with the autosave's.
            if (!candidate.source.isEmpty() && QFileInfo::exists(candidate.source)) {
                candidate.olderThanSource =
                    sourceModified >= 0 ? modifiedMs(candidate.source) != sourceModified
                                        : QFileInfo(candidate.source).lastModified() >= candidate.when;
                if (candidate.olderThanSource &&
                    candidate.when.addDays(kOlderCopyKeepDays) < QDateTime::currentDateTime()) {
                    spdlog::info("Deleting {}: older than its saved file and autosaved over {} days ago",
                                 folder.toStdString(), kOlderCopyKeepDays);
                    discardFolder(folder);
                    continue;
                }
            }
            candidates.push_back(std::move(candidate));
        }
        QDir().rmdir(sessionPath); // only if nothing is left in it
    }
    // Markers of sessions that crashed before their first autosave.
    const QDir sessions(sessionsFolder(m_data));
    for (const QString& file : sessions.entryList({QStringLiteral("*.lock")}, QDir::Files)) {
        const QString session = QFileInfo(file).completeBaseName();
        if (session != m_id) {
            sessionIsOver(m_data, session);
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const RecoveryCandidate& a, const RecoveryCandidate& b) { return a.when > b.when; });
    return candidates;
}

void RecoverySession::discard(const RecoveryCandidate& candidate) { discardFolder(candidate.folder); }

void RecoverySession::discardFolder(const QString& folder) {
    m_claims.erase(folder); // unlocks: the claim's file is open while held, and is in the folder
    removeSceneFolder(folder);
}

void RecoverySession::adopt(const RecoveryCandidate& candidate) {
    if (!m_adopted.contains(candidate.folder)) {
        m_adopted << candidate.folder;
    }
}

void RecoverySession::endCleanly() {
    if (m_ended) {
        return;
    }
    m_ended = true;
    m_claims.clear(); // before the adopted folders go: each claim's file is in its folder
    QDir(sessionFolder()).removeRecursively();
    for (const QString& folder : m_adopted) {
        removeSceneFolder(folder);
    }
    if (m_marker != nullptr) {
        m_marker->unlock(); // removes the marker: this session ended cleanly
        m_marker.reset();
    }
}

QString sceneKey(const QString& sourcePath, const QString& sceneName) {
    // Up to 40 letters, digits, '-' and '_' (anything else becomes '_'): safe in a path.
    const auto folderSafe = [](const QString& text) {
        QString base = text.left(40);
        for (QChar& c : base) {
            if (!(c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_'))) {
                c = QLatin1Char('_');
            }
        }
        return base;
    };
    if (sourcePath.isEmpty()) {
        const QString name = sceneName.trimmed().isEmpty() ? QStringLiteral("untitled") : sceneName.trimmed();
        return folderSafe(name);
    }
    const QString base = folderSafe(QFileInfo(sourcePath).completeBaseName());
    const QByteArray path = QFileInfo(sourcePath).absoluteFilePath().toUtf8();
    return base + QStringLiteral("-") + QStringLiteral("%1").arg(fnv1a(path), 8, 16, QLatin1Char('0'));
}

QString freeSceneKey(const QString& sessionFolder, const QString& key) {
    QString free = key;
    for (int number = 2; QFileInfo::exists(QDir(sessionFolder).filePath(free)); ++number) {
        free = key + QStringLiteral("-%1").arg(number);
    }
    return free;
}

QString nextAutosavePath(const QString& folder) {
    const QStringList files = autosavesIn(folder);
    const qint64 last = files.isEmpty() ? 0 : std::max<qint64>(0, sequenceOf(files.last()));
    return QDir(folder).filePath(QStringLiteral("autosave-%1.cumadh").arg(last + 1, 6, 10, QLatin1Char('0')));
}

bool writeSceneInfo(const QString& folder, const QString& name, const QString& source) {
    QSaveFile file(QDir(folder).filePath(kSceneInfo));
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    QJsonObject object{{QStringLiteral("name"), name}, {QStringLiteral("source"), source}};
    if (const qint64 modified = source.isEmpty() ? -1 : modifiedMs(source); modified >= 0) {
        object.insert(kSourceModified, static_cast<double>(modified)); // exact below 2^53 ms
    }
    file.write(QJsonDocument(object).toJson());
    return file.commit();
}

void pruneAutosaves(const QString& folder, int keep) {
    const QStringList files = autosavesIn(folder);
    for (qsizetype i = 0; i + keep < files.size(); ++i) {
        QFile::remove(QDir(folder).filePath(files[i]));
    }
}

void removeSceneFolder(const QString& folder) {
    QDir(folder).removeRecursively();
    QDir().rmdir(QFileInfo(folder).absolutePath()); // the session's folder, if now empty
}

} // namespace cumadh::app
