#include "app/alpha_shelf.h"

#include "app/qt_paths.h"
#include "core/image/image.h"
#include "io/image/image_io.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cumadh::app {
namespace {

// The SHA-256 of the bytes of the file at path; empty when it cannot be read.
QByteArray contentHash(const QString& path) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
        return {};
    }
    return hash.result();
}

} // namespace

QString defaultAssetsDirectory() {
    // Where each layout puts the assets, relative to the executable's folder
    // (cmake/CumadhInstall.cmake, ADR-027 and ADR-029).
    const QDir executableDir(QCoreApplication::applicationDirPath());
    for (const QString& relative : {QStringLiteral("assets"),                    // Windows, every build tree
                                    QStringLiteral("../Resources/assets"),       // Cumadh.app/Contents/MacOS
                                    QStringLiteral("../share/cumadh/assets")}) { // Linux, <prefix>/bin
        const QString candidate = QDir::cleanPath(executableDir.filePath(relative));
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }
    // No source-tree fallback: it would put the build machine's path in every shipped binary
    // (TD-098), and the build copies the assets beside the executable anyway.
    const QString expected = QDir::cleanPath(executableDir.filePath(QStringLiteral("assets")));
    spdlog::warn(
        "Cumadh's assets were not found beside the executable ({}): the libraries and starters are empty",
        expected.toStdString());
    return expected;
}

std::shared_ptr<const sculpt::AlphaImage> decodeAlphaImage(const QString& path, QString* error) {
    const io::ImageReadResult read = io::readImage(toPath(path));
    if (!read.ok()) {
        spdlog::warn("An alpha image could not be read: {}", read.error);
        if (error != nullptr) {
            *error = QCoreApplication::translate("AlphaShelf", "%1 is not an image Cumadh can read")
                         .arg(QFileInfo(path).fileName());
        }
        return nullptr;
    }
    const Image& image = read.image;
    const int channels = image.channels();
    const bool hasAlpha = channels == 2 || channels == 4;
    const std::size_t pixels =
        static_cast<std::size_t>(image.width()) * static_cast<std::size_t>(image.height());
    std::string message;
    std::optional<sculpt::AlphaImage> decoded;
    if (const std::vector<uint8_t>* bytes = image.uint8Samples()) {
        // 8-bit files (the default libraries): integer maths, so a grey PNG's bytes are
        // the alpha's bytes exactly. Grey from RGB by Rec. 709 luma weights (54, 183, 19
        // of 256), times the alpha channel (transparent counts as black).
        std::vector<uint8_t> samples(pixels);
        for (std::size_t p = 0; p < pixels; ++p) {
            const uint8_t* s = bytes->data() + p * static_cast<std::size_t>(channels);
            int grey = channels >= 3 ? (54 * s[0] + 183 * s[1] + 19 * s[2] + 128) >> 8 : s[0];
            if (hasAlpha) {
                grey = (grey * s[channels - 1] + 127) / 255;
            }
            samples[p] = static_cast<uint8_t>(grey);
        }
        decoded = sculpt::AlphaImage::fromBytes(image.width(), image.height(), samples, message);
    } else {
        // 16-bit and float files (TIFF, EXR): the same in floats, clamped to [0, 1] (an
        // EXR may hold anything; NaN counts as black).
        std::vector<float> samples(pixels);
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                float grey = channels >= 3
                                 ? 0.2126f * image.sample(x, y, 0) + 0.7152f * image.sample(x, y, 1) +
                                       0.0722f * image.sample(x, y, 2)
                                 : image.sample(x, y, 0);
                if (hasAlpha) {
                    grey *= image.sample(x, y, channels - 1);
                }
                samples[static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width()) +
                        static_cast<std::size_t>(x)] = grey > 0.0f ? std::min(grey, 1.0f) : 0.0f;
            }
        }
        decoded = sculpt::AlphaImage::fromFloats(image.width(), image.height(), samples, message);
    }
    if (!decoded) {
        if (error != nullptr) {
            *error =
                QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(message));
        }
        return nullptr;
    }
    return std::make_shared<const sculpt::AlphaImage>(std::move(*decoded));
}

QImage alphaThumbnail(const sculpt::AlphaImage& image, int size) {
    QImage grey(image.width(), image.height(), QImage::Format_Grayscale8);
    for (int y = 0; y < image.height(); ++y) {
        uchar* row = grey.scanLine(y);
        for (int x = 0; x < image.width(); ++x) {
            row[x] = static_cast<uchar>(std::lround(std::clamp(image.texel(x, y), 0.0f, 1.0f) * 255.0f));
        }
    }
    return grey.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

AlphaShelf::AlphaShelf(sculpt::AlphaKind kind, QString builtinFolder, QString userFolder, QObject* parent)
    : QObject(parent), m_kind(kind), m_builtinFolder(std::move(builtinFolder)),
      m_userFolder(std::move(userFolder)) {
    reload();
}

void AlphaShelf::reload() {
    m_items.clear();
    m_warnings.clear();
    addFolder(m_builtinFolder, false);
    if (QFileInfo::exists(m_userFolder)) {
        addFolder(m_userFolder, true);
    }
    for (const QString& warning : m_warnings) {
        spdlog::warn("{}", warning.toStdString());
    }
    emit changed();
}

void AlphaShelf::addFolder(const QString& folder, bool user) {
    std::string error;
    const std::optional<sculpt::AlphaLibrary> library =
        sculpt::loadAlphaFolder(toPath(folder), m_kind, error);
    if (!library) {
        m_warnings << QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(folder),
                                                   QString::fromStdString(error));
        return;
    }
    for (const sculpt::AlphaEntry& entry : library->entries) {
        const QString path = QString::fromStdU16String(entry.file.u16string());
        QString problem;
        std::shared_ptr<const sculpt::AlphaImage> image = decodeAlphaImage(path, &problem);
        if (!image) {
            m_warnings << problem;
            continue;
        }
        Item item;
        item.name = QString::fromStdString(entry.name);
        if (user && find(item.name) != nullptr) {
            item.name = QCoreApplication::translate("AlphaShelf", "%1 (user)").arg(item.name);
        }
        item.description = QString::fromStdString(entry.description);
        for (const std::string& tag : entry.tags) {
            item.tags << QString::fromStdString(tag);
        }
        item.path = path;
        item.user = user;
        item.thumbnail = alphaThumbnail(*image, kThumbnailSize);
        item.image = std::move(image);
        m_items.push_back(std::move(item));
    }
}

const AlphaShelf::Item* AlphaShelf::find(const QString& name) const {
    for (const Item& item : m_items) {
        if (item.name == name) {
            return &item;
        }
    }
    return nullptr;
}

std::shared_ptr<const sculpt::AlphaImage> AlphaShelf::image(const QString& name) const {
    const Item* item = find(name);
    return item != nullptr ? item->image : nullptr;
}

QStringList AlphaShelf::addUserImages(const QStringList& files, QString* error) {
    QStringList problems;
    QStringList added;
    if (!QDir().mkpath(m_userFolder)) {
        problems << QCoreApplication::translate("AlphaShelf", "The folder %1 could not be created.")
                        .arg(QDir::toNativeSeparators(m_userFolder));
    } else {
        for (const QString& file : files) {
            const QFileInfo info(file);
            QString problem;
            if (!sculpt::isAlphaImageFile(toPath(file)) || !decodeAlphaImage(file, &problem)) {
                problems << (problem.isEmpty()
                                 ? QCoreApplication::translate("AlphaShelf", "%1 is not a PNG, TIFF "
                                                                             "or EXR image")
                                       .arg(info.fileName())
                                 : problem);
                continue;
            }
            // The same image as one already on the shelf (QA 2026-10: rocks.png added again was
            // listed twice, as "Rocks (user)"): said, not copied.
            const QByteArray hash = contentHash(file);
            const auto same = std::find_if(m_items.begin(), m_items.end(), [&hash](const Item& item) {
                return !hash.isEmpty() && contentHash(item.path) == hash;
            });
            if (same != m_items.end()) {
                problems << QCoreApplication::translate("AlphaShelf",
                                                        "%1 is already in the library as “%2”; it "
                                                        "was not added again.")
                                .arg(info.fileName(), same->name);
                continue;
            }
            const QString target = QDir(m_userFolder).filePath(info.fileName());
            if (QFileInfo::exists(target) || !QFile::copy(file, target)) {
                problems << QCoreApplication::translate("AlphaShelf",
                                                        "%1 could not be copied (a file of that name "
                                                        "may already be there)")
                                .arg(info.fileName());
                continue;
            }
            added << info.completeBaseName();
        }
    }
    reload();
    if (error != nullptr) {
        *error = problems.join(QLatin1Char('\n'));
    }
    return added;
}

} // namespace cumadh::app
