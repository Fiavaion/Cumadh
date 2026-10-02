#pragma once

// Conversions between Qt strings and std::filesystem paths.

#include <QByteArray>
#include <QString>

#include <filesystem>
#include <string>

namespace cre::app {

// QString -> filesystem path without going through the process's narrow code page, so
// non-Latin file names survive on Windows.
inline std::filesystem::path toPath(const QString& text) {
    const QByteArray utf8 = text.toUtf8();
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(utf8.constData()),
                                               static_cast<std::size_t>(utf8.size())));
}

// Filesystem path -> QString, through UTF-8 for the same reason.
inline QString toQString(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(text.data()), static_cast<qsizetype>(text.size()));
}

} // namespace cre::app
