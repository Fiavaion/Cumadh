#include "app/layer_controller.h"

#include "app/level_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/multires/multires_mesh.h"
#include "core/multires/sculpt_layers.h"
#include "core/scene/scene.h"
#include "core/undo/layer_commands.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cumadh::app {

LayerController::LayerController(VulkanViewport* viewport, LevelController* levels, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_levels(levels) {
    connect(m_viewport, &VulkanViewport::sceneChanged, this, [this] {
        m_current.clear(); // the keys point into the old scene's meshes
        emit layersChanged();
    });
    connect(m_viewport, &VulkanViewport::objectLevelChanged, this, &LayerController::layersChanged);
    connect(m_levels, &LevelController::levelsChanged, this, &LayerController::layersChanged);
    connect(m_levels, &LevelController::historyChanged, this, &LayerController::layersChanged);
    connect(m_levels, &LevelController::busyChanged, this, &LayerController::layersChanged);
}

MultiresMesh* LayerController::target(std::size_t* object) const {
    const std::optional<std::size_t> index = m_levels->targetObject();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!index || !scene || *index >= scene->objects.size()) {
        return nullptr;
    }
    if (object != nullptr) {
        *object = *index;
    }
    return &scene->objects[*index].mesh;
}

const LayerStack* LayerController::layers() const {
    const MultiresMesh* mesh = target(nullptr);
    return mesh != nullptr ? &mesh->layers(mesh->activeLevel()) : nullptr;
}

std::size_t LayerController::level() const {
    const MultiresMesh* mesh = target(nullptr);
    return mesh != nullptr ? mesh->activeLevel() : 0;
}

QString LayerController::objectName() const {
    std::size_t object = 0;
    if (target(&object) == nullptr) {
        return {};
    }
    return QString::fromStdString(m_viewport->scene()->objects[object].name);
}

uint32_t LayerController::currentOf(const MultiresMesh& mesh, std::size_t level) const {
    const auto found = m_current.find(Key{&mesh, level});
    if (found == m_current.end() || mesh.layers(level).find(found->second) == nullptr) {
        return kBaseDetail;
    }
    return found->second;
}

uint32_t LayerController::currentLayer() const {
    const MultiresMesh* mesh = target(nullptr);
    return mesh != nullptr ? currentOf(*mesh, mesh->activeLevel()) : kBaseDetail;
}

void LayerController::setCurrentLayer(uint32_t id) {
    const MultiresMesh* mesh = target(nullptr);
    if (mesh == nullptr || currentLayer() == id) {
        return;
    }
    m_current[Key{mesh, mesh->activeLevel()}] = id;
    emit currentLayerChanged();
}

QString LayerController::layerName(const MultiresMesh& mesh, std::size_t level, uint32_t id) const {
    const SculptLayer* layer = mesh.layers(level).find(id);
    return layer != nullptr ? QString::fromStdString(layer->name) : QString();
}

void LayerController::run(std::size_t object, std::unique_ptr<Command> command, const QString& done,
                          std::optional<uint32_t> select) {
    const MultiresMesh* mesh = &m_viewport->sharedScene()->objects[object].mesh;
    const std::size_t level = mesh->activeLevel();
    m_levels->runLayerCommand(object, std::move(command), done, [this, mesh, level, select](bool applied) {
        if (applied && select) {
            m_current[Key{mesh, level}] = *select;
        }
        emit layersChanged();
    });
}

bool LayerController::layerTarget(std::size_t* object, MultiresMesh** mesh, uint32_t* id, bool allowBase) {
    *mesh = target(object);
    if (*mesh == nullptr) {
        emit message(tr("There is no object to work on."));
        return false;
    }
    if ((*mesh)->activeLevel() == 0) {
        emit message(
            tr("Sculpt layers need a subdivision level: add one with Mesh > Add New Subdivision Level."));
        return false;
    }
    if (*id == kBaseDetail) {
        *id = currentOf(**mesh, (*mesh)->activeLevel());
    }
    if (*id == kBaseDetail && !allowBase) {
        emit message(tr("Choose a layer in the Layers panel first."));
        return false;
    }
    return true;
}

void LayerController::newLayer() {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    uint32_t id = kBaseDetail;
    if (!layerTarget(&object, &mesh, &id, true)) {
        return;
    }
    const std::size_t level = mesh->activeLevel();
    const uint32_t newId = mesh->layers(level).nextId;
    //: the name of a new sculpt layer; %1 a number
    const QString name = tr("Layer %1").arg(newId);
    run(object, std::make_unique<AddLayerCommand>(*mesh, level, name.toStdString()),
        tr("Added sculpt layer “%1” at level %2").arg(name).arg(level), newId);
}

void LayerController::duplicateLayer() {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    uint32_t id = kBaseDetail;
    if (!layerTarget(&object, &mesh, &id)) {
        return;
    }
    const std::size_t level = mesh->activeLevel();
    //: the name of a duplicated sculpt layer; %1 the original's name
    const QString name = tr("%1 copy").arg(layerName(*mesh, level, id));
    run(object, std::make_unique<DuplicateLayerCommand>(*mesh, level, id, name.toStdString()),
        tr("Duplicated sculpt layer “%1”").arg(layerName(*mesh, level, id)), mesh->layers(level).nextId);
}

void LayerController::deleteLayer() {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    uint32_t id = kBaseDetail;
    if (!layerTarget(&object, &mesh, &id)) {
        return;
    }
    const std::size_t level = mesh->activeLevel();
    const LayerStack& stack = mesh->layers(level);
    const std::size_t index = *stack.indexOf(id);
    const uint32_t below = index > 0 ? stack.layers[index - 1].id : kBaseDetail;
    run(object, std::make_unique<DeleteLayerCommand>(*mesh, level, id),
        tr("Deleted sculpt layer “%1”").arg(layerName(*mesh, level, id)), below);
}

void LayerController::mergeDown() {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    uint32_t id = kBaseDetail;
    if (!layerTarget(&object, &mesh, &id)) {
        return;
    }
    const std::size_t level = mesh->activeLevel();
    const LayerStack& stack = mesh->layers(level);
    const std::size_t index = *stack.indexOf(id);
    const SculptLayer& upper = stack.layers[index];
    const SculptLayer* lower = index > 0 ? &stack.layers[index - 1] : nullptr;
    const QString name = QString::fromStdString(upper.name);
    if (!upper.visible || (lower != nullptr && !lower->visible)) {
        emit message(
            tr("Only visible layers can be merged: show “%1” and the layer below it first.").arg(name));
        return;
    }
    if (upper.locked || (lower != nullptr && lower->locked)) {
        emit message(
            tr("Locked layers cannot be merged: unlock “%1” and the layer below it first.").arg(name));
        return;
    }
    const QString into = lower != nullptr ? QString::fromStdString(lower->name) : tr("the base detail");
    run(object, std::make_unique<MergeLayerDownCommand>(*mesh, level, id),
        tr("Merged sculpt layer “%1” into %2").arg(name, into), lower != nullptr ? lower->id : kBaseDetail);
}

void LayerController::moveUp() {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    uint32_t id = kBaseDetail;
    if (!layerTarget(&object, &mesh, &id)) {
        return;
    }
    const std::size_t level = mesh->activeLevel();
    if (*mesh->layers(level).indexOf(id) + 1 >= mesh->layers(level).layers.size()) {
        emit message(tr("“%1” is already the top layer.").arg(layerName(*mesh, level, id)));
        return;
    }
    run(object, std::make_unique<MoveLayerCommand>(*mesh, level, id, +1),
        tr("Moved sculpt layer “%1” up").arg(layerName(*mesh, level, id)));
}

void LayerController::moveDown() {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    uint32_t id = kBaseDetail;
    if (!layerTarget(&object, &mesh, &id)) {
        return;
    }
    const std::size_t level = mesh->activeLevel();
    if (*mesh->layers(level).indexOf(id) == 0) {
        emit message(tr("“%1” is already the bottom layer.").arg(layerName(*mesh, level, id)));
        return;
    }
    run(object, std::make_unique<MoveLayerCommand>(*mesh, level, id, -1),
        tr("Moved sculpt layer “%1” down").arg(layerName(*mesh, level, id)));
}

void LayerController::rename(uint32_t id, const QString& name) {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    const QString trimmed = name.trimmed();
    if (!layerTarget(&object, &mesh, &id) || trimmed.isEmpty()) {
        return;
    }
    const std::size_t level = mesh->activeLevel();
    run(object, LayerPropertyCommand::rename(*mesh, level, id, trimmed.toStdString()),
        tr("Renamed sculpt layer “%1” to “%2”").arg(layerName(*mesh, level, id), trimmed));
}

void LayerController::setVisible(uint32_t id, bool visible) {
    if (m_levels->refuseWhileBusy()) {
        emit layersChanged(); // puts the panel's control back, once the job is done
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    if (!layerTarget(&object, &mesh, &id)) {
        emit layersChanged(); // puts the panel's check box back
        return;
    }
    const std::size_t level = mesh->activeLevel();
    const QString name = layerName(*mesh, level, id);
    run(object, LayerPropertyCommand::visible(*mesh, level, id, visible),
        visible ? tr("Showed sculpt layer “%1”").arg(name) : tr("Hid sculpt layer “%1”").arg(name));
}

void LayerController::setLocked(uint32_t id, bool locked) {
    if (m_levels->refuseWhileBusy()) {
        emit layersChanged(); // puts the panel's control back, once the job is done
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    if (!layerTarget(&object, &mesh, &id)) {
        emit layersChanged();
        return;
    }
    const std::size_t level = mesh->activeLevel();
    const QString name = layerName(*mesh, level, id);
    run(object, LayerPropertyCommand::locked(*mesh, level, id, locked),
        locked ? tr("Locked sculpt layer “%1”").arg(name) : tr("Unlocked sculpt layer “%1”").arg(name));
}

void LayerController::setOpacity(uint32_t id, int percent) {
    if (m_levels->refuseWhileBusy()) {
        emit layersChanged(); // puts the panel's control back, once the job is done
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    if (!layerTarget(&object, &mesh, &id)) {
        emit layersChanged();
        return;
    }
    const std::size_t level = mesh->activeLevel();
    const int clamped = std::clamp(percent, -100, 100);
    run(object, LayerPropertyCommand::opacity(*mesh, level, id, static_cast<float>(clamped) / 100.0f),
        tr("Sculpt layer “%1”: opacity %2 %").arg(layerName(*mesh, level, id)).arg(clamped));
}

void LayerController::toggleVisible() {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    uint32_t id = kBaseDetail;
    if (layerTarget(&object, &mesh, &id)) {
        if (const SculptLayer* layer = mesh->layers(mesh->activeLevel()).find(id)) {
            setVisible(id, !layer->visible);
        }
    }
}

void LayerController::toggleLocked() {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    std::size_t object = 0;
    MultiresMesh* mesh = nullptr;
    uint32_t id = kBaseDetail;
    if (layerTarget(&object, &mesh, &id)) {
        if (const SculptLayer* layer = mesh->layers(mesh->activeLevel()).find(id)) {
            setLocked(id, !layer->locked);
        }
    }
}

std::optional<uint32_t> LayerController::strokeLayer(std::size_t object, QString* refusal) const {
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!scene || object >= scene->objects.size()) {
        return kBaseDetail;
    }
    const MultiresMesh& mesh = scene->objects[object].mesh;
    const std::size_t level = mesh.activeLevel();
    const uint32_t id = currentOf(mesh, level);
    const QString name = layerName(mesh, level, id);
    switch (layerWriteRefusal(mesh.layers(level), id)) {
    case LayerRefusal::None: return id;
    case LayerRefusal::Locked:
        *refusal = tr("The stroke was not applied: sculpt layer “%1” is locked.").arg(name);
        break;
    case LayerRefusal::Hidden:
        *refusal =
            tr("The stroke was not applied: sculpt layer “%1” is hidden. Show it to sculpt on it.").arg(name);
        break;
    case LayerRefusal::Transparent:
        *refusal =
            tr("The stroke was not applied: sculpt layer “%1” is at 0 % opacity. Raise it to sculpt on it.")
                .arg(name);
        break;
    case LayerRefusal::Missing: return kBaseDetail;
    }
    return std::nullopt;
}

} // namespace cumadh::app
