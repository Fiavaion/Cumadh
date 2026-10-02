#include "app/material_controller.h"

#include "app/objects_dock.h"
#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/image/image.h"
#include "core/image/udim.h"
#include "core/json/json.h"
#include "core/scene/scene.h"
#include "io/image/image_io.h"
#include "io/image/udim.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <spdlog/spdlog.h>

namespace cre::app {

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
    m_images.clear();
    emit changed();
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

std::vector<render::MaterialTextureTile> MaterialController::tilesOf(const QString& path, QString& error) {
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
    } else {
        files.emplace_back(kFirstUdim, path);
    }
    std::vector<render::MaterialTextureTile> result;
    for (const auto& [tile, file] : files) {
        std::shared_ptr<const Image>& image = m_images[file];
        if (!image) {
            io::ImageReadResult read = io::readImage(toPath(file));
            if (!read.ok()) {
                error = QString::fromStdString(read.error);
                m_images.remove(file);
                continue;
            }
            image = std::make_shared<const Image>(std::move(read.image));
        }
        result.push_back({tile, image});
    }
    return result;
}

void MaterialController::show(std::size_t index) {
    auto binding = std::make_shared<render::MaterialBinding>();
    binding->material = m_materials[index];
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (std::size_t c = 0; c < kMaterialChannelCount; ++c) {
        const MaterialChannelSlot& slot = binding->material.channels[c];
        if (slot.texture.empty()) {
            continue;
        }
        QString error;
        const QString path = QString::fromStdString(slot.texture);
        binding->textures[c] = tilesOf(path, error);
        if (!error.isEmpty()) {
            //: %1 channel name (diffuse, gloss...), %2 why
            emit message(
                tr("A %1 texture could not be read: %2")
                    .arg(QString::fromLatin1(materialChannelId(static_cast<MaterialChannel>(c))), error));
        }
    }
    QApplication::restoreOverrideCursor();
    m_viewport->setMaterial(index, std::move(binding));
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
    if (tilesOf(texture, why).empty()) {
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
    for (std::size_t i = 0; i < m_materials.size(); ++i) {
        show(i);
    }
}

bool MaterialController::saveMaterial(const QString& path, QString* error) const {
    QFile file(path);
    const std::string text = json::write(materialToJson(material()));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        file.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size())) {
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
            *error = tr("%1 is not a material Cré can read: %2")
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

} // namespace cre::app
