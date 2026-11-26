#pragma once

// Conversions between Qt strings and std::filesystem paths.

#include <QByteArray>
#include <QString>

#include <filesystem>
#include <string>

namespace cumadh::app {

// QString -> filesystem path without going through the process's narrow code page, so
// non-Latin file names survive on Windows.
inline std::filesystem::path toPath(const QString& text) {
    const QByteArray utf8 = text.toUtf8();
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.constData()),
                                               static_cast<std::size_t>(utf8.size())));
}

// A path as typed or pasted into a path field: surrounding white space and one pair of
// surrounding quotes removed, as Windows 11's "Copy as path" and Linux file managers add
// them ("C:\maps\head.exr"; QA 2026-10: such a path was refused as "no file"). The quotes
// are not part of a real file name on Windows, where a name cannot hold '"'.
inline QString typedPath(const QString& text) {
    QString path = text.trimmed();
    if (path.size() >= 2 && (path.front() == QLatin1Char('"') || path.front() == QLatin1Char('\'')) &&
        path.back() == path.front()) {
        path = path.mid(1, path.size() - 2).trimmed();
    }
    return path;
}

// Filesystem path -> QString, through UTF-8 for the same reason.
inline QString toQString(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()), static_cast<qsizetype>(text.size()));
}

} // namespace cumadh::app
