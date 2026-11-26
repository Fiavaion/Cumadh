#include "app/extract_maps_controller.h"

#include "app/background_job.h"
#include "app/material_controller.h"
#include "app/objects_dock.h"
#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/image/udim.h"
#include "core/scene/scene.h"
#include "io/image/image_io.h"
#include "io/image/udim.h"

#include "app/app_settings.h"
#include <QDir>
#include <QStandardPaths>

#include <memory>
#include <mutex>

namespace cumadh::app {

namespace {

const QString kFolderKey = QStringLiteral("extract/folder");

// The tile written at the request's depth and format, or why not.
std::optional<Image> forDepth(const Image& baked, const ExtractRequest& request, bool& clamped,
                              std::string& error) {
    if (request.depth == MapDepth::Bits32 || request.format == MapFormat::Exr) {
        return baked; // floats (a 16-bit EXR is written as half floats)
    }
    for (float v : *baked.floatSamples()) {
        if (v < 0.0f || v > 1.0f) {
            clamped = true;
            break;
        }
    }
    return baked.converted(request.depth == MapDepth::Bits8 ? PixelType::UInt8 : PixelType::UInt16, error);
}

struct Outcome {
    bake::BakeResult bake;
    std::string error;
    QStringList files;
    QStringList notes;
    QString normalPattern; // a tangent normal map to apply to the material
    bool directXGreen = false;
};

} // namespace

ExtractMapsController::ExtractMapsController(QWidget* window, VulkanViewport* viewport, ObjectsDock* objects,
                                             MaterialController* materials, std::function<QString()> refusal)
    : QObject(window), m_window(window), m_viewport(viewport), m_objects(objects), m_materials(materials),
      m_refusal(std::move(refusal)) {}

void ExtractMapsController::showDialog() {
    const Scene* scene = m_viewport->scene();
    std::vector<ExtractObject> objects;
    if (scene != nullptr) {
        for (const SceneObject& object : scene->objects) {
            objects.push_back({QString::fromStdString(object.name), object.mesh.levelCount(),
                               object.mesh.activeLevel(), !object.mesh.base().uvs.empty()});
        }
    }
    QString folder = appSettings().value(kFolderKey).toString();
    if (folder.isEmpty()) {
        folder = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    }
    auto* dialog =
        new ExtractMapsDialog(std::move(objects), m_objects->currentObject().value_or(0), folder, m_window);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const ExtractRequest request = dialog->request();
        appSettings().setValue(kFolderKey, request.folder);
        run(request);
    });
    dialog->open();
}

void ExtractMapsController::run(const ExtractRequest& request) {
    QString refused = m_job != nullptr ? tr("Maps are already being extracted.") : m_refusal();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (refused.isEmpty() && (scene == nullptr || request.targetObject >= scene->objects.size() ||
                              request.sourceObject >= scene->objects.size())) {
        refused = tr("The target or source model is no longer in the scene.");
    }
    if (refused.isEmpty()) {
        const MultiresMesh& target = scene->objects[request.targetObject].mesh;
        const MultiresMesh& source = scene->objects[request.sourceObject].mesh;
        if (request.targetLevel >= target.levelCount() || request.sourceLevel >= source.levelCount()) {
            refused = tr("The chosen level does not exist.");
        } else if (!source.isCurrent(request.sourceLevel) || !target.isCurrent(request.targetLevel)) {
            refused =
                tr("Level %1 waits to be updated after an edit below it: show it (Page Up), then extract "
                   "again.")
                    .arg(std::max(request.sourceLevel, request.targetLevel));
        }
    }
    if (!refused.isEmpty()) {
        const QString text = tr("No maps were extracted: %1").arg(refused);
        emit message(text);
        emit finished(false, text, {});
        return;
    }
    if (!QDir().mkpath(request.folder)) { // before the bake, not after it
        const QString text = tr("No maps were extracted: the folder %1 could not be created.")
                                 .arg(QDir::toNativeSeparators(request.folder));
        emit message(text);
        emit finished(false, text, {});
        return;
    }
    auto outcome = std::make_shared<Outcome>();
    const std::shared_ptr<std::timed_mutex> lock = m_viewport->sharedMeshLock();
    m_job = BackgroundJob::start(
        m_window, tr("Extract Texture Maps"), tr("Extracting maps…"), true,
        [scene, lock, request, outcome](JobProgress& progress) {
            bake::BakeSettings settings = request.settings;
            bake::BakeInput input;
            {
                const std::scoped_lock held(*lock);
                const MultiresMesh& target = scene->objects[request.targetObject].mesh;
                const MultiresMesh& source = scene->objects[request.sourceObject].mesh;
                if (!request.sourceIsOtherObject) {
                    if (!bake::levelsInput(target, request.targetLevel, request.sourceLevel, input, settings,
                                           outcome->error)) {
                        return;
                    }
                } else {
                    input.target = &target.level(request.targetLevel);
                    input.source = &source.level(request.sourceLevel);
                    // Smoothing the target to the source's level applies when the source's
                    // base has the target level's topology (a copy subdivided further).
                    const bool sameTopology = source.base().faces == input.target->faces &&
                                              source.base().corners == input.target->corners;
                    settings.smoothSteps = sameTopology ? static_cast<uint32_t>(request.sourceLevel) : 0u;
                }
                bake::BakeControl control;
                control.cancel = &progress.cancel;
                control.progress = [&progress](double fraction) { progress.report(0.9 * fraction); };
                outcome->bake = bake::bakeMaps(input, settings, control);
            }
            if (!outcome->bake.ok) {
                return;
            }
            io::ImageWriteOptions options;
            options.exrPixel = request.depth == MapDepth::Bits16 ? io::ExrPixel::Half : io::ExrPixel::Float;
            for (const bake::BakedMap& map : outcome->bake.maps) {
                const QString name = mapFileName(request, map.request);
                const std::filesystem::path pattern = toPath(QDir(request.folder).filePath(name));
                bool clamped = false;
                for (const bake::BakedTile& tile : map.tiles) {
                    std::optional<Image> image = forDepth(tile.image, request, clamped, outcome->error);
                    if (!image) {
                        return;
                    }
                    const std::filesystem::path file = io::udimTilePath(pattern, tile.tile.number());
                    if (std::string failed = io::writeImage(file, *image, options); !failed.empty()) {
                        outcome->error = failed;
                        return;
                    }
                    outcome->files << toQString(file);
                }
                if (clamped) {
                    outcome->notes
                        << tr("%1 has values outside 0-1, clamped at this bit depth (use 32-bit or "
                              "Normalise).")
                               .arg(name);
                }
                if (map.request.kind == bake::MapKind::TangentNormal && outcome->normalPattern.isEmpty() &&
                    !map.tiles.empty()) {
                    const bool single =
                        map.tiles.size() == 1 && map.tiles.front().tile.number() == kFirstUdim;
                    outcome->normalPattern =
                        toQString(single ? io::udimTilePath(pattern, kFirstUdim) : pattern);
                    outcome->directXGreen = map.request.green == bake::GreenChannel::DirectX;
                }
                if (map.request.kind == bake::MapKind::Displacement && map.request.normalise) {
                    outcome->notes << tr("%1: midpoint %2, scale %3.")
                                          .arg(name)
                                          .arg(static_cast<double>(map.midpoint))
                                          .arg(static_cast<double>(map.scale));
                }
            }
            progress.report(1.0);
        },
        [this, outcome, request](const QString& failure) {
            m_job = nullptr;
            QString text;
            bool ok = false;
            if (!failure.isEmpty()) {
                text = tr("Map extraction failed: %1").arg(failure);
            } else if (outcome->bake.cancelled) {
                text = tr("Map extraction was cancelled.");
            } else if (!outcome->error.empty() || !outcome->bake.ok) {
                const std::string why = !outcome->error.empty() ? outcome->error : outcome->bake.error;
                text = tr("Map extraction failed: %1").arg(QString::fromStdString(why));
            } else {
                ok = true;
                text = tr("Extracted %n file(s) into %1.", nullptr, static_cast<int>(outcome->files.size()))
                           .arg(QDir::toNativeSeparators(request.folder));
                if (!outcome->bake.note.empty()) {
                    text += QStringLiteral(" ") + QString::fromStdString(outcome->bake.note);
                }
                if (outcome->bake.misses > 0) {
                    text += QStringLiteral(" ") +
                            tr("%1 % of the samples found no source surface; a larger search "
                               "distance may reach it.")
                                .arg(100.0 * static_cast<double>(outcome->bake.misses) /
                                         static_cast<double>(std::max<uint64_t>(1, outcome->bake.samples)),
                                     0, 'f', 1);
                }
                for (const QString& note : outcome->notes) {
                    text += QStringLiteral(" ") + note;
                }
                if (request.applyNormalToMaterial && !outcome->normalPattern.isEmpty()) {
                    Material material = m_materials->materialOf(request.targetObject);
                    MaterialChannelSlot& normal = material.channel(MaterialChannel::Normal);
                    normal.enabled = true;
                    normal.texture = outcome->normalPattern.toStdString();
                    material.normalFlipGreen = outcome->directXGreen;
                    m_materials->setMaterialOf(request.targetObject, material);
                    text += QStringLiteral(" ") + tr("The normal map is now the material's Normal texture.");
                }
            }
            emit message(text);
            emit finished(ok, text, outcome->files);
        });
}

void ExtractMapsController::shutDown() {
    if (m_job != nullptr) {
        m_job->cancelAndWait();
        m_job = nullptr;
    }
}

} // namespace cumadh::app
