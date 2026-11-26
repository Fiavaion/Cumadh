#include "app/material_controller.h"

#include "app/objects_dock.h"
#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/image/image.h"
#include "core/image/udim.h"
#include "core/json/json.h"
#include "core/math/run_catching.h"
#include "core/scene/scene.h"
#include "io/image/image_io.h"
#include "io/image/udim.h"
#include "platform/crash_handler.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QThreadPool>

#include <spdlog/spdlog.h>

namespace cumadh::app {

MaterialController::MaterialController(VulkanViewport* viewport, ObjectsDock* objects, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_objects(objects) {
    connect(m_viewport, &VulkanViewport::sceneChanged, this, &MaterialController::onSceneChanged);
    connect(m_objects, &ObjectsDock::currentObjectChanged, this, &MaterialController::changed);
    onSceneChanged();
}

std::optional<std::size_t> MaterialController::currentObject() const {
    const std::optional<std::size_t> current = m_objects->currentObject();
    return current && *current < m_materials.size() ? current : std::nullopt;
}

QString MaterialController::currentObjectName() const {
    const std::optional<std::size_t> current = currentObject();
    const Scene* scene = m_viewport->scene();
    return current && scene != nullptr ? QString::fromStdString(scene->objects[*current].name) : QString();
}

Material MaterialController::material() const {
    const std::optional<std::size_t> current = currentObject();
    return current ? m_materials[*current] : defaultMaterial();
}

void MaterialController::onSceneChanged() {
    const Scene* scene = m_viewport->scene();
    m_materials.assign(scene != nullptr ? scene->objects.size() : 0, defaultMaterial());
    m_requests.assign(m_materials.size(), 0);
    m_images.clear();
    m_failed.clear();
    emit changed();
}

void MaterialController::refresh(std::size_t index) {
    if (index < m_materials.size()) {
        show(index);
        emit paintedChannelsChanged();
    }
}

bool MaterialController::channelPainted(MaterialChannel channel) const {
    const std::optional<std::size_t> current = currentObject();
    return current && m_paintTiles && !m_paintTiles(*current, channel).empty();
}

void MaterialController::setMaterial(const Material& material) {
    if (const std::optional<std::size_t> current = currentObject()) {
        setMaterialOf(*current, material);
    }
}

void MaterialController::setMaterialOf(std::size_t index, const Material& material) {
    if (index >= m_materials.size()) {
        return;
    }
    m_materials[index] = material;
    show(index);
    emit changed();
}

QString MaterialController::udimPatternFor(const QString& path) {
    const QFileInfo info(path);
    const QString name = info.fileName();
    // The last run of exactly four digits between separators: "skin.1001.png", "skin_1002.exr".
    static const QRegularExpression tile(QStringLiteral("(?<![0-9])([1-9][0-9]{3})(?![0-9])"));
    QRegularExpressionMatch last;
    for (QRegularExpressionMatchIterator it = tile.globalMatch(name); it.hasNext();) {
        last = it.next();
    }
    if (!last.hasMatch() || last.captured(1).toInt() < kFirstUdim) {
        return path;
    }
    QString patternName = name;
    patternName.replace(last.capturedStart(1), 4,
                        QString::fromLatin1(io::kUdimToken.data(), static_cast<int>(io::kUdimToken.size())));
    const QString pattern = info.dir().filePath(patternName);
    std::string error;
    const auto tiles = io::findUdimTiles(toPath(pattern), error);
    return tiles && tiles->size() > 1 ? pattern : path;
}

std::vector<std::pair<int, QString>> MaterialController::tileFilesOf(const QString& path,
                                                                     QString& error) const {
    std::vector<std::pair<int, QString>> files; // tile, file
    if (io::isUdimPattern(toPath(path))) {
        std::string why;
        const auto tiles = io::findUdimTiles(toPath(path), why);
        if (!tiles || tiles->empty()) {
            error = tiles ? tr("no tile of %1 was found").arg(QFileInfo(path).fileName())
                          : QString::fromStdString(why);
            return {};
        }
        for (const io::UdimTileFile& tile : *tiles) {
            const std::u8string utf8 = tile.path.u8string();
            files.emplace_back(tile.tile, QString::fromUtf8(reinterpret_cast<const char*>(utf8.data()),
                                                            static_cast<qsizetype>(utf8.size())));
        }
    } else if (QFileInfo(path).isFile()) {
        files.emplace_back(kFirstUdim, path);
    } else {
        error = tr("there is no file %1").arg(QFileInfo(path).fileName());
    }
    return files;
}

void MaterialController::load(std::size_t index, QStringList files) {
    const uint64_t request = ++m_requests[index];
    ++m_loading;
    // Read off the UI thread (TD-001's lesson for meshes, here for 8 k UDIM sets); the
    // results come back on the UI thread through the application object, which outlives
    // this controller, and are dropped if the controller is gone.
    QThreadPool::globalInstance()->start([self = QPointer<MaterialController>(this), index, request, files] {
        platform::prepareThreadForCrashes(); // a pool thread: cheap to ask again (TD-045)
        auto images = std::make_shared<std::vector<std::pair<QString, std::shared_ptr<const Image>>>>();
        auto failures = std::make_shared<std::vector<std::pair<QString, QString>>>();
        for (const QString& file : files) {
            // Nothing may leave a pool thread's function (M4 review B1): a texture too large
            // for memory is reported like any unreadable file.
            io::ImageReadResult read;
            const ThreadFailure failure = runCatching([&] {
                read = io::readImage(toPath(file));
                if (read.ok()) {
                    images->emplace_back(file, std::make_shared<const Image>(std::move(read.image)));
                }
            });
            if (failure.failed()) {
                failures->emplace_back(file, QString::fromStdString(failure.describe()));
            } else if (!read.ok()) {
                failures->emplace_back(file, QString::fromStdString(read.error));
            }
        }
        QMetaObject::invokeMethod(
            qApp,
            [self, index, request, images, failures] {
                if (self.isNull()) {
                    return;
                }
                --self->m_loading;
                for (const auto& [file, image] : *images) {
                    self->m_images.insert(file.toStdString(), image);
                    self->m_failed.remove(file);
                }
                for (const auto& [file, why] : *failures) {
                    self->m_failed.insert(file, why);
                }
                // A newer request for this object (a later change) shows it when it is in.
                if (index < self->m_requests.size() && self->m_requests[index] == request) {
                    self->show(index);
                }
                if (self->m_loading == 0) {
                    emit self->texturesLoaded();
                }
            },
            Qt::QueuedConnection);
    });
}

void MaterialController::show(std::size_t index) {
    auto binding = std::make_shared<render::MaterialBinding>();
    binding->material = m_materials[index];
    QStringList missing;
    for (std::size_t c = 0; c < kMaterialChannelCount; ++c) {
        const auto channel = static_cast<MaterialChannel>(c);
        if (m_paintTiles) {
            if (std::vector<render::MaterialTextureTile> painted = m_paintTiles(index, channel);
                !painted.empty()) {
                binding->textures[c] = std::move(painted); // the paint replaces the file
                continue;
            }
        }
        const MaterialChannelSlot& slot = binding->material.channels[c];
        if (slot.texture.empty()) {
            continue;
        }
        QString error;
        for (const auto& [tile, file] : tileFilesOf(QString::fromStdString(slot.texture), error)) {
            if (std::shared_ptr<const Image> image = m_images.find(file.toStdString())) {
                binding->textures[c].push_back({tile, std::move(image), nullptr});
            } else if (const auto failed = m_failed.constFind(file); failed != m_failed.constEnd()) {
                error = *failed;
            } else if (!missing.contains(file)) {
                missing << file;
            }
        }
        if (!error.isEmpty()) {
            //: %1 channel name (diffuse, gloss...), %2 why
            emit message(tr("A %1 texture could not be read: %2")
                             .arg(QString::fromLatin1(materialChannelId(channel)), error));
        }
    }
    m_viewport->setMaterial(index, std::move(binding)); // what is in now; the rest follows
    if (!missing.isEmpty()) {
        load(index, missing);
    }
}

bool MaterialController::setChannelTexture(MaterialChannel channel, const QString& path, QString* error) {
    const std::optional<std::size_t> current = currentObject();
    if (!current) {
        if (error != nullptr) {
            *error = tr("There is no object to give the texture to.");
        }
        return false;
    }
    const QString texture = udimPatternFor(path);
    QString why;
    if (tileFilesOf(texture, why).empty()) { // the files are read in the background
        if (error != nullptr) {
            *error = tr("%1 could not be read: %2").arg(QFileInfo(path).fileName(), why);
        }
        return false;
    }
    Material changedMaterial = m_materials[*current];
    changedMaterial.channel(channel).texture = texture.toStdString();
    changedMaterial.channel(channel).enabled = true;
    setMaterialOf(*current, changedMaterial);
    return true;
}

void MaterialController::clearChannelTexture(MaterialChannel channel) {
    if (const std::optional<std::size_t> current = currentObject()) {
        Material changedMaterial = m_materials[*current];
        changedMaterial.channel(channel).texture.clear();
        setMaterialOf(*current, changedMaterial);
    }
}

void MaterialController::reloadTextures() {
    m_images.clear();
    m_failed.clear();
    for (std::size_t i = 0; i < m_materials.size(); ++i) {
        show(i);
    }
}

bool MaterialController::saveMaterial(const QString& path, QString* error) const {
    // QSaveFile: the old file stays until the new one is whole on disk (audit 2026-11-25 M5).
    QSaveFile file(path);
    const std::string text = json::write(materialToJson(material()));
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size()) ||
        !file.commit()) {
        if (error != nullptr) {
            *error = tr("%1 could not be written.").arg(QFileInfo(path).fileName());
        }
        return false;
    }
    return true;
}

bool MaterialController::loadMaterial(const QString& path, QString* error) {
    std::string text;
    std::string why;
    std::optional<Material> loaded;
    if (json::readSettingsFile(toPath(path), text, why)) {
        if (const std::optional<json::Value> document = json::parse(text, why)) {
            loaded = materialFromJson(*document, why);
        }
    }
    if (!loaded) {
        if (error != nullptr) {
            *error = tr("%1 is not a material Cumadh can read: %2")
                         .arg(QFileInfo(path).fileName(), QString::fromStdString(why));
        }
        return false;
    }
    for (MaterialChannelSlot& slot : loaded->channels) {
        if (!slot.texture.empty() && QFileInfo(QString::fromStdString(slot.texture)).isRelative()) {
            slot.texture =
                QFileInfo(path).dir().absoluteFilePath(QString::fromStdString(slot.texture)).toStdString();
        }
    }
    setMaterial(*loaded);
    return true;
}

} // namespace cumadh::app
