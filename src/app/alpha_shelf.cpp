#include "app/alpha_shelf.h"

#include "app/qt_paths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <spdlog/spdlog.h>

#include <span>
#include <string>
#include <utility>

namespace cre::app {

QString defaultAssetsDirectory() {
    const QString nextToExecutable =
        QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("assets"));
    if (QFileInfo::exists(nextToExecutable)) {
        return nextToExecutable;
    }
    return QStringLiteral(CRE_SOURCE_ASSETS_DIR);
}

std::shared_ptr<const sculpt::AlphaImage> decodeAlphaImage(const QString& path, QString* error) {
    QImage image(path);
    if (image.isNull()) {
        if (error != nullptr) {
            *error = QCoreApplication::translate("AlphaShelf", "%1 is not an image Cré can read")
                         .arg(QFileInfo(path).fileName());
        }
        return nullptr;
    }
    // Grey from the colour, times the alpha channel (transparent counts as black).
    const QImage grey = image.convertToFormat(QImage::Format_Grayscale8);
    const QImage alpha = image.hasAlphaChannel() ? image.convertToFormat(QImage::Format_Alpha8) : QImage();
    std::vector<uint8_t> samples(static_cast<std::size_t>(grey.width()) *
                                 static_cast<std::size_t>(grey.height()));
    for (int y = 0; y < grey.height(); ++y) {
        const uchar* row = grey.constScanLine(y);
        const uchar* alphaRow = alpha.isNull() ? nullptr : alpha.constScanLine(y);
        for (int x = 0; x < grey.width(); ++x) {
            const int value = alphaRow != nullptr ? (row[x] * alphaRow[x] + 127) / 255 : row[x];
            samples[static_cast<std::size_t>(y) * static_cast<std::size_t>(grey.width()) +
                    static_cast<std::size_t>(x)] = static_cast<uint8_t>(value);
        }
    }
    std::string message;
    std::optional<sculpt::AlphaImage> decoded = sculpt::AlphaImage::fromBytes(
        grey.width(), grey.height(), std::span<const uint8_t>(samples), message);
    if (!decoded) {
        if (error != nullptr) {
            *error =
                QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), QString::fromStdString(message));
        }
        return nullptr;
    }
    return std::make_shared<const sculpt::AlphaImage>(std::move(*decoded));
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
        item.path = path;
        item.user = user;
        item.image = std::move(image);
        item.thumbnail =
            QImage(path)
                .convertToFormat(QImage::Format_Grayscale8)
                .scaled(kThumbnailSize, kThumbnailSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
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

} // namespace cre::app
