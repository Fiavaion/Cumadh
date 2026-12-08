#include "app/help/docs_locator.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

namespace cumadh::app {

QString findDocsDirectory(const QString& executableDir, const QString& fallbackDir) {
    const QDir dir(executableDir);
    for (const QString& relative : {QStringLiteral("docs"),                    // Windows, every build tree
                                    QStringLiteral("../Resources/docs"),       // Cumadh.app/Contents/MacOS
                                    QStringLiteral("../share/cumadh/docs")}) { // Linux, <prefix>/bin
        const QString candidate = QDir::cleanPath(dir.filePath(relative));
        if (QFileInfo::exists(QDir(candidate).filePath(QLatin1String(kGuideIndexPage)))) {
            return candidate;
        }
    }
    return fallbackDir;
}

QString defaultDocsDirectory() {
    // Not the source tree's docs/user: that would put the build machine's path in every shipped
    // binary (TD-098), and the build copies the guide beside the executable anyway.
    const QString executableDir = QCoreApplication::applicationDirPath();
    return findDocsDirectory(executableDir,
                             QDir::cleanPath(QDir(executableDir).filePath(QStringLiteral("docs"))));
}

QStringList localLinkTargets(const QString& markdown) {
    // Inline links and images, [text](target) or [text](target "title"). The guide uses no
    // reference-style links.
    static const QRegularExpression link(QStringLiteral(R"(\]\(\s*<?([^)\s>]+)>?(?:\s+"[^"]*")?\s*\))"));
    static const QRegularExpression scheme(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*:"));
    QStringList targets;
    for (QRegularExpressionMatchIterator it = link.globalMatch(markdown); it.hasNext();) {
        QString target = it.next().captured(1);
        if (target.startsWith(QLatin1Char('#')) || scheme.match(target).hasMatch()) {
            continue;
        }
        target = target.section(QLatin1Char('#'), 0, 0);
        if (!target.isEmpty() && !targets.contains(target)) {
            targets << target;
        }
    }
    return targets;
}

} // namespace cumadh::app
