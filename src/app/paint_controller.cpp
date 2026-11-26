#include "app/paint_controller.h"

#include "app/alpha_shelf.h"
#include "app/level_controller.h"
#include "app/material_controller.h"
#include "app/paint_stroke_job.h"
#include "app/qt_paths.h"
#include "app/stencil_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/image/udim.h"
#include "core/math/worker_pool.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "io/image/image_io.h"
#include "paint/channel_stack.h"
#include "paint/paint_layer_commands.h"
#include "paint/uv_raster.h"
#include "sculpt/dab_alpha.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <set>
#include <utility>

namespace cumadh::app {

// One scene's paint: an entry per scene object (null until the object has paint), the
// sink to the render thread and the pool the level worker's flushes share out on. Shared
// with the jobs that use it, so a job keeps the scene it started on.
struct PaintController::Scene {
    std::vector<std::shared_ptr<PaintObject>> objects;
    VulkanViewport::TexturePatchSink sink;
    VulkanViewport::PaintJobSink jobSink;
    std::shared_ptr<WorkerPool> pool = std::make_shared<WorkerPool>();
};

QString paintBrushTitle(paint::PaintBrushKind brush) {
    switch (brush) {
    case paint::PaintBrushKind::Paint: return PaintController::tr("Paint Brush");
    case paint::PaintBrushKind::Airbrush: return PaintController::tr("Airbrush");
    case paint::PaintBrushKind::DryBrush: return PaintController::tr("Dry Brush");
    case paint::PaintBrushKind::Clone: return PaintController::tr("Clone");
    case paint::PaintBrushKind::Projection: return PaintController::tr("Projection");
    case paint::PaintBrushKind::Eraser: return PaintController::tr("Paint Erase");
    }
    return {};
}

QString paintChannelTitle(paint::PaintChannel channel) {
    switch (channel) {
    case paint::PaintChannel::Diffuse: return PaintController::tr("Diffuse");
    case paint::PaintChannel::Specular: return PaintController::tr("Specular");
    case paint::PaintChannel::Gloss: return PaintController::tr("Gloss");
    case paint::PaintChannel::Bump: return PaintController::tr("Bump");
    case paint::PaintChannel::Normal: return PaintController::tr("Normal");
    case paint::PaintChannel::Reflection: return PaintController::tr("Reflection");
    case paint::PaintChannel::Emissive: return PaintController::tr("Emissive");
    case paint::PaintChannel::Opacity: return PaintController::tr("Opacity");
    case paint::PaintChannel::Incandescence: return PaintController::tr("Incandescence");
    }
    return {};
}

PaintController::PaintController(VulkanViewport* viewport, LevelController* levels,
                                 MaterialController* materials, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_levels(levels), m_materials(materials) {
    for (std::size_t k = 0; k < kPaintBrushCount; ++k) {
        m_presets[k] = paint::defaultPaintPreset(static_cast<paint::PaintBrushKind>(k));
    }
    connect(m_viewport, &VulkanViewport::sceneChanged, this, &PaintController::onSceneChanged);
    connect(m_viewport, &VulkanViewport::rendererStarted, this, &PaintController::resendAll);
    connect(m_levels, &LevelController::levelsChanged, this, &PaintController::layersChanged);
    connect(m_levels, &LevelController::historyChanged, this, &PaintController::layersChanged);
    connect(m_levels, &LevelController::busyChanged, this, &PaintController::layersChanged);
    m_levels->setPaintFlush([this] { return flushForJob(); });
    m_materials->setPaintTiles(
        [this](std::size_t object, MaterialChannel channel) { return materialTiles(object, channel); });
    onSceneChanged();
}

PaintController::~PaintController() = default;

void PaintController::onSceneChanged() {
    auto scene = std::make_shared<Scene>();
    const cumadh::Scene* shown = m_viewport->scene();
    scene->objects.resize(shown != nullptr ? shown->objects.size() : 0);
    scene->sink = m_viewport->texturePatchSink();
    scene->jobSink = m_viewport->paintJobSink();
    m_scene = std::move(scene); // a job still running keeps the old one
    m_current.clear();
    emit layersChanged();
}

bool PaintController::gpuPainting() const { return m_gpuAllowed && m_viewport->gpuPainting(); }

void PaintController::useGpu(PaintChannelTextures& textures) const {
    if (gpuPainting()) {
        textures.setGpu(m_scene->jobSink, m_viewport->paintBudget());
    }
}

void PaintController::resendAll() {
    // A render thread (re)started with empty paint textures: the stroke worker sends every
    // painted tile again, after whatever it is doing (paint_textures.h), on the GPU path if
    // the new renderer paints on the GPU (ADR-023).
    const bool gpu = gpuPainting();
    if (m_gpuAllowed && !m_viewport->gpuPainting()) {
        //: %1 is the reason, in English
        emit message(
            tr("Painting runs on the CPU: %1").arg(QString::fromStdString(m_viewport->gpuPaintingWhy())));
    }
    if (!m_runOnWorker || std::none_of(m_scene->objects.begin(), m_scene->objects.end(),
                                       [](const auto& object) { return object != nullptr; })) {
        return;
    }
    m_runOnWorker([scene = m_scene, gpu, budget = m_viewport->paintBudget()] {
        for (const std::shared_ptr<PaintObject>& object : scene->objects) {
            if (object) {
                for (auto& [channel, textures] : object->textures) {
                    textures->setGpu(gpu ? scene->jobSink : nullptr, budget);
                }
                object->resend(scene->pool.get(), scene->sink);
            }
        }
    });
}

std::function<void(uint64_t)> PaintController::flushForJob() const {
    return [scene = m_scene](uint64_t sourceNs) {
        for (const std::shared_ptr<PaintObject>& object : scene->objects) {
            if (object) {
                object->flush(scene->pool.get(), scene->sink, sourceNs);
            }
        }
    };
}

std::shared_ptr<PaintObject> PaintController::objectFor(std::size_t object) const {
    return object < m_scene->objects.size() ? m_scene->objects[object] : nullptr;
}

std::shared_ptr<PaintObject> PaintController::paintObject(std::size_t object) const {
    return objectFor(object);
}

const paint::PaintDocument* PaintController::document(std::size_t object) const {
    const std::shared_ptr<PaintObject> paint = objectFor(object);
    return paint ? &paint->document : nullptr;
}

PaintController::SceneDocuments PaintController::sceneDocuments() const {
    SceneDocuments result;
    result.owner = m_scene;
    for (const std::shared_ptr<PaintObject>& object : m_scene->objects) {
        result.documents.push_back(object ? &object->document : nullptr);
    }
    return result;
}

std::vector<int> PaintController::udimsOf(std::size_t object) const {
    const cumadh::Scene* scene = m_viewport->scene();
    if (scene == nullptr || object >= scene->objects.size()) {
        return {};
    }
    // The base mesh's UVs: every level's UVs are subdivided inside the same tiles.
    const Mesh& base = scene->objects[object].mesh.level(0);
    std::set<int> udims;
    for (uint32_t f = 0; f < base.faceCount() && !base.uvs.empty(); ++f) {
        const Face& face = base.faces[f];
        Vec2 centre;
        for (uint32_t c = 0; c < face.cornerCount; ++c) {
            centre = centre + base.uvs[face.firstCorner + c];
        }
        if (const int udim = paint::udimOf(centre / static_cast<float>(face.cornerCount)); udim != 0) {
            udims.insert(udim);
        }
    }
    return {udims.begin(), udims.end()};
}

std::shared_ptr<void> PaintController::swapPaint(std::size_t object, std::shared_ptr<void> paint) {
    if (object >= m_scene->objects.size()) {
        return paint;
    }
    std::shared_ptr<void> taken;
    {
        // The stroke worker's jobs (a resend after a render-thread start) read the slots under
        // the mesh lock.
        const std::lock_guard lock(*m_viewport->sharedMeshLock());
        taken = std::move(m_scene->objects[object]);
        m_scene->objects[object] = std::static_pointer_cast<PaintObject>(paint);
    }
    // The object's current layers belonged to the document swapped out.
    std::erase_if(m_current, [object](const auto& entry) { return entry.first.first == object; });
    m_materials->refresh(object);
    emit layersChanged();
    return taken;
}

bool PaintController::adoptDocument(std::size_t object, paint::PaintDocument document, QString* error) {
    const auto fail = [error](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    if (object >= m_scene->objects.size()) {
        return fail(tr("There is no such object to give the paint to."));
    }
    if (!m_levels->idle()) {
        return fail(tr("Cumadh is still working on the last command; try again when it has finished."));
    }
    const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
    if (!lock.owns_lock()) {
        return fail(tr("Cumadh is still working on the last command; try again when it has finished."));
    }
    const std::vector<int> udims = udimsOf(object);
    auto paint = std::make_shared<PaintObject>();
    paint->document = std::move(document);
    for (const auto& [channel, stack] : paint->document.channels()) {
        if (const std::optional<MaterialChannel> shown = materialChannelOf(channel)) {
            paint->textures[channel] = std::make_unique<PaintChannelTextures>(stack, udims, *shown);
            useGpu(*paint->textures[channel]);
        }
    }
    m_scene->objects[object] = paint;
    m_materials->refresh(object);
    if (m_runOnWorker) {
        // The composites as the layers give them, then every painted tile to the GPU. On the
        // GPU path the GPU composites them (and they are read back), as every composite there
        // (ADR-023 (a)), so a composite after Open is the one that was saved.
        m_runOnWorker([paint, scene = m_scene] {
            for (auto& [channel, stack] : paint->document.channels()) {
                const auto shown = paint->textures.find(channel);
                if (shown != paint->textures.end() && shown->second->gpu()) {
                    stack.markAllDirty();
                } else {
                    stack.recompositeAll(scene->pool.get());
                }
            }
            paint->flush(scene->pool.get(), scene->sink, 0); // the GPU channels: composited and shown
            for (auto& [channel, textures] : paint->textures) {
                if (!textures->gpu()) {
                    textures->resend(*paint->document.channel(channel), scene->pool.get(), scene->sink);
                }
            }
        });
    }
    emit layersChanged();
    return true;
}

// ---- Mode, brushes, colour ------------------------------------------------------------

void PaintController::setPaintMode(bool on) {
    if (on != m_paintMode) {
        m_paintMode = on;
        emit modeChanged(on);
    }
}

void PaintController::setBrush(paint::PaintBrushKind brush) {
    if (brush != m_brush) {
        m_brush = brush;
        emit brushChanged(brush);
    }
    setPaintMode(true);
}

void PaintController::setSize(float pixels) {
    const float size = std::clamp(std::round(pixels), 1.0f, sculpt::BrushPreset::kMaxSize);
    if (size != currentPreset().size) {
        currentPreset().size = size;
        emit settingsChanged();
    }
}

void PaintController::setStrength(float strength) {
    const float value = std::clamp(std::round(strength), 0.0f, 100.0f);
    if (value != currentPreset().strength) {
        currentPreset().strength = value;
        emit settingsChanged();
    }
}

void PaintController::setColour(Vec3 linear) {
    const Vec3 clamped{std::clamp(linear.x, 0.0f, 1.0f), std::clamp(linear.y, 0.0f, 1.0f),
                       std::clamp(linear.z, 0.0f, 1.0f)};
    if (!(clamped == m_colour)) {
        m_colour = clamped;
        emit colourChanged();
    }
}

void PaintController::pushSwatch(Vec3 colour) {
    std::erase(m_swatches, colour);
    m_swatches.insert(m_swatches.begin(), colour);
    if (m_swatches.size() > kSwatchCount) {
        m_swatches.resize(kSwatchCount);
    }
    emit swatchesChanged();
}

void PaintController::setDryDepth(float depth) { m_dryDepth = std::clamp(depth, 0.01f, 1.0f); }

void PaintController::setCloneOffset(Vec2 offset) { m_cloneOffset = offset; }

// ---- Channels -------------------------------------------------------------------------

void PaintController::setChannel(paint::PaintChannel channel) {
    if (channel != m_channel) {
        m_channel = channel;
        emit layersChanged();
    }
}

std::optional<std::size_t> PaintController::targetObject() const { return m_levels->targetObject(); }

QString PaintController::objectName() const {
    const std::optional<std::size_t> object = targetObject();
    const cumadh::Scene* scene = m_viewport->scene();
    return object && scene != nullptr ? QString::fromStdString(scene->objects[*object].name) : QString();
}

const paint::ChannelStack* PaintController::stack() const {
    const std::optional<std::size_t> object = targetObject();
    const std::shared_ptr<PaintObject> paint = object ? objectFor(*object) : nullptr;
    return paint ? paint->document.channel(m_channel) : nullptr;
}

std::vector<int> PaintController::targetUdims() const {
    const std::optional<std::size_t> object = targetObject();
    return object ? udimsOf(*object) : std::vector<int>{};
}

bool PaintController::setupChannel(int side, const paint::TextureFormat& format, QString* error) {
    const auto fail = [error](const QString& why) {
        if (error != nullptr) {
            *error = why;
        }
        return false;
    };
    const std::optional<std::size_t> object = targetObject();
    if (!object) {
        return fail(tr("There is no object to paint."));
    }
    if (!m_levels->idle()) {
        return fail(tr("Cumadh is still working on the last command; try again when it has finished."));
    }
    const std::vector<int> udims = targetUdims();
    if (udims.empty()) {
        return fail(tr("This object has no UVs, so it cannot be painted. Run Mesh > UV > Auto UV first."));
    }
    std::string why;
    if (!paint::validFormat(format, why) || !paint::TiledTexture::validSide(side)) {
        return fail(tr("That texture size or format cannot be used."));
    }
    const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
    if (!lock.owns_lock()) {
        return fail(tr("Cumadh is still working on the last command; try again when it has finished."));
    }
    std::shared_ptr<PaintObject>& paint = m_scene->objects[*object];
    if (!paint) {
        paint = std::make_shared<PaintObject>();
    }
    if (paint->document.channel(m_channel) != nullptr) {
        return fail(tr("The %1 channel is already set up.").arg(paintChannelTitle(m_channel)));
    }
    paint::ChannelStack* stack = paint->document.addChannel(m_channel, side, format);
    if (stack == nullptr) {
        return fail(tr("That texture size or format cannot be used."));
    }
    const uint32_t first = stack->addLayer(tr("Paint Layer 1").toStdString());
    if (const std::optional<MaterialChannel> shown = materialChannelOf(m_channel)) {
        paint->textures[m_channel] = std::make_unique<PaintChannelTextures>(*stack, udims, *shown);
        useGpu(*paint->textures[m_channel]);
    }
    m_current[{*object, m_channel}] = first;
    m_materials->refresh(*object); // the material now shows the channel's textures
    emit layersChanged();
    //: %1 channel, %2 size in texels, %n number of UDIM tiles
    emit message(tr("The %1 channel is set up: %2 x %2 texels, %n UDIM tile(s).", nullptr,
                    static_cast<int>(udims.size()))
                     .arg(paintChannelTitle(m_channel))
                     .arg(side));
    return true;
}

std::vector<render::MaterialTextureTile> PaintController::materialTiles(std::size_t object,
                                                                        MaterialChannel channel) const {
    const std::shared_ptr<PaintObject> paint = objectFor(object);
    if (!paint) {
        return {};
    }
    for (const auto& [painted, textures] : paint->textures) {
        if (textures->materialChannel() == channel) {
            return textures->tiles();
        }
    }
    return {};
}

// ---- Layers ---------------------------------------------------------------------------

uint32_t PaintController::currentLayer() const {
    const std::optional<std::size_t> object = targetObject();
    const paint::ChannelStack* channel = stack();
    if (!object || channel == nullptr) {
        return 0;
    }
    const auto found = m_current.find({*object, m_channel});
    if (found != m_current.end() && channel->layer(found->second) != nullptr) {
        return found->second;
    }
    return channel->layers().empty() ? 0 : channel->layers().back().id; // the top layer
}

void PaintController::setCurrentLayer(uint32_t id) {
    const std::optional<std::size_t> object = targetObject();
    if (object && id != currentLayer()) {
        m_current[{*object, m_channel}] = id;
        emit currentLayerChanged();
    }
}

paint::ChannelStack* PaintController::targetStack(std::size_t* object) {
    const std::optional<std::size_t> target = targetObject();
    const std::shared_ptr<PaintObject> paint = target ? objectFor(*target) : nullptr;
    paint::ChannelStack* channel = paint ? paint->document.channel(m_channel) : nullptr;
    if (channel == nullptr) {
        emit message(
            tr("Set up the %1 channel first (Paint > Set Up Channel).").arg(paintChannelTitle(m_channel)));
        return nullptr;
    }
    *object = *target;
    return channel;
}

uint32_t PaintController::layerOrCurrent(uint32_t id) {
    const uint32_t layer = id != 0 ? id : currentLayer();
    if (layer == 0) {
        emit message(tr("This channel has no paint layer."));
    }
    return layer;
}

void PaintController::run(std::size_t object, std::unique_ptr<Command> command, const QString& done,
                          std::optional<uint32_t> select) {
    const paint::PaintChannel channel = m_channel;
    m_levels->runLayerCommand(object, std::move(command), done,
                              [this, object, channel, select](bool applied) {
                                  if (applied && select) {
                                      m_current[{object, channel}] = *select;
                                  }
                                  emit layersChanged();
                              });
}

void PaintController::newLayer() {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    if (channel == nullptr) {
        return;
    }
    const uint32_t id = channel->nextLayerId(); // what the command's first redo gives it
    const QString name = tr("Paint Layer %1").arg(id);
    run(object, std::make_unique<paint::AddPaintLayer>(*channel, name.toStdString()),
        tr("Added paint layer “%1”.").arg(name), id);
}

void PaintController::duplicateLayer() {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(0) : 0;
    if (layer != 0) {
        const uint32_t copy = channel->nextLayerId();
        run(object, std::make_unique<paint::DuplicatePaintLayer>(*channel, layer),
            tr("Duplicated the paint layer."), copy);
    }
}

void PaintController::deleteLayer() {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(0) : 0;
    if (layer != 0) {
        run(object, std::make_unique<paint::DeletePaintLayer>(*channel, layer),
            tr("Deleted the paint layer."));
    }
}

void PaintController::mergeDown() {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(0) : 0;
    if (layer == 0) {
        return;
    }
    const std::optional<std::size_t> index = channel->indexOf(layer);
    if (!index || *index == 0) {
        emit message(tr("There is no paint layer below this one to merge into."));
        return;
    }
    // Merging would paint a locked layer, or bring a hidden layer's paint into view.
    if (channel->layers()[*index - 1].locked) {
        emit message(tr("The paint layer below is locked: unlock it to merge into it."));
        return;
    }
    if (!channel->layers()[*index].visible) {
        emit message(tr("This paint layer is hidden: show it to merge it down."));
        return;
    }
    const uint32_t below = channel->layers()[*index - 1].id;
    run(object, std::make_unique<paint::MergePaintLayerDown>(*channel, layer),
        tr("Merged the paint layer down."), below);
}

void PaintController::moveUp() {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(0) : 0;
    if (layer != 0) {
        run(object, std::make_unique<paint::MovePaintLayer>(*channel, layer, true),
            tr("Moved the paint layer up."));
    }
}

void PaintController::moveDown() {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(0) : 0;
    if (layer != 0) {
        run(object, std::make_unique<paint::MovePaintLayer>(*channel, layer, false),
            tr("Moved the paint layer down."));
    }
}

namespace {

// A properties command for `layer` of `stack` with `change` applied to its properties.
std::unique_ptr<Command> propertiesCommand(paint::ChannelStack& stack, uint32_t layer,
                                           const std::function<void(paint::PaintLayerProperties&)>& change,
                                           std::string label) {
    const paint::PaintLayer* current = stack.layer(layer);
    if (current == nullptr) {
        return nullptr;
    }
    paint::PaintLayerProperties after = paint::propertiesOf(*current);
    change(after);
    if (after == paint::propertiesOf(*current)) {
        return nullptr;
    }
    return std::make_unique<paint::SetPaintLayerProperties>(stack, layer, std::move(after), std::move(label));
}

} // namespace

void PaintController::rename(uint32_t id, const QString& name) {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(id) : 0;
    if (layer == 0 || name.trimmed().isEmpty()) {
        return;
    }
    const std::string text = name.trimmed().toStdString();
    if (auto command = propertiesCommand(
            *channel, layer, [&text](paint::PaintLayerProperties& p) { p.name = text; },
            "Rename paint layer")) {
        run(object, std::move(command), tr("Renamed the paint layer."));
    }
}

void PaintController::setVisible(uint32_t id, bool visible) {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(id) : 0;
    if (layer == 0) {
        return;
    }
    if (auto command = propertiesCommand(
            *channel, layer, [visible](paint::PaintLayerProperties& p) { p.visible = visible; },
            visible ? "Show paint layer" : "Hide paint layer")) {
        run(object, std::move(command), visible ? tr("Showed the paint layer.") : tr("Hid the paint layer."));
    }
}

void PaintController::setLocked(uint32_t id, bool locked) {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(id) : 0;
    if (layer == 0) {
        return;
    }
    if (auto command = propertiesCommand(
            *channel, layer, [locked](paint::PaintLayerProperties& p) { p.locked = locked; },
            locked ? "Lock paint layer" : "Unlock paint layer")) {
        run(object, std::move(command),
            locked ? tr("Locked the paint layer.") : tr("Unlocked the paint layer."));
    }
}

void PaintController::setOpacity(uint32_t id, int percent) {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(id) : 0;
    if (layer == 0) {
        return;
    }
    const float opacity = static_cast<float>(std::clamp(percent, 0, 100)) / 100.0f;
    if (auto command = propertiesCommand(
            *channel, layer, [opacity](paint::PaintLayerProperties& p) { p.opacity = opacity; },
            "Paint layer opacity")) {
        run(object, std::move(command), tr("Paint layer opacity: %1 %").arg(std::clamp(percent, 0, 100)));
    }
}

void PaintController::setBlendMode(uint32_t id, paint::BlendMode mode) {
    std::size_t object = 0;
    paint::ChannelStack* channel = targetStack(&object);
    const uint32_t layer = channel != nullptr ? layerOrCurrent(id) : 0;
    if (layer == 0) {
        return;
    }
    if (auto command = propertiesCommand(
            *channel, layer, [mode](paint::PaintLayerProperties& p) { p.blend = mode; },
            "Paint layer blend mode")) {
        run(object, std::move(command), tr("Changed the paint layer's blend mode."));
    }
}

// ---- Strokes --------------------------------------------------------------------------

std::shared_ptr<const paint::ProjectionImage> PaintController::projectionImage(QString* refusal) {
    const AlphaShelf::Item* item =
        m_stencil != nullptr && m_stencils != nullptr ? m_stencils->find(m_stencil->name()) : nullptr;
    if (item == nullptr) {
        *refusal = tr("Projection paints the stencil's image: choose a stencil first (Stencils panel).");
        return nullptr;
    }
    std::shared_ptr<const paint::ProjectionImage>& image = m_projectionImages[item->path];
    if (!image) {
        const io::ImageReadResult read = io::readImage(toPath(item->path));
        image = read.ok() ? paint::ProjectionImage::fromImage(read.image) : nullptr;
        if (!image) {
            m_projectionImages.remove(item->path);
            *refusal = tr("The stencil's image could not be read for Projection.");
            return nullptr;
        }
    }
    return image;
}

std::unique_ptr<sculpt::WorkerStroke>
PaintController::makeStroke(std::size_t object, const Camera& camera,
                            std::shared_ptr<const sculpt::AlphaImage> stampImage,
                            const sculpt::StrokeStencil& stencil, QString* refusal) {
    const std::shared_ptr<PaintObject> paint = objectFor(object);
    const paint::ChannelStack* channel = paint ? paint->document.channel(m_channel) : nullptr;
    if (channel == nullptr) {
        *refusal = tr("Set up the %1 channel of this object first (Paint > Set Up Channel).")
                       .arg(paintChannelTitle(m_channel));
        return nullptr;
    }
    const auto found = m_current.find({object, m_channel});
    const uint32_t layer = found != m_current.end() && channel->layer(found->second) != nullptr
                               ? found->second
                               : (channel->layers().empty() ? 0 : channel->layers().back().id);
    if (layer == 0 || !channel->acceptsPaint(layer)) {
        *refusal = tr("The current paint layer is hidden or locked, or there is none.");
        return nullptr;
    }
    paint::PaintSettings settings;
    settings.brush = m_brush;
    settings.preset = currentPreset();
    settings.colour = {m_colour.x, m_colour.y, m_colour.z, 1.0f};
    settings.dryDepth = m_dryDepth;
    settings.cloneOffset = m_cloneOffset;
    settings.stampImage = settings.preset.stamp.enabled ? std::move(stampImage) : nullptr;
    settings.stencil = stencil;
    settings.padding = paint::seamPaddingFor(channel->side()); // past every UV seam (paint_settings.h)
    if (m_brush == paint::PaintBrushKind::Projection) {
        settings.projection = projectionImage(refusal);
        if (!settings.projection) {
            return nullptr;
        }
        settings.projectionPlacement = stencil.placement;
        settings.stencil = {}; // the stencil's image is painted, not used as a mask
    }
    if (m_brush != paint::PaintBrushKind::Eraser && m_brush != paint::PaintBrushKind::Clone &&
        m_brush != paint::PaintBrushKind::Projection) {
        pushSwatch(m_colour);
    }
    const std::shared_ptr<Scene> scene = m_scene;
    // A GPU stroke that had to go on on the CPU says so (from the stroke worker; the window
    // joins the worker before this controller goes, ADR-011 "Lifetime").
    auto notice = [this](PaintFallback why) {
        QMetaObject::invokeMethod(
            this,
            [this, why] {
                ++m_fallbacks;
                emit message(
                    why == PaintFallback::Budget
                        ? tr("This stroke needed more GPU memory than the paint budget; it was painted "
                             "on the CPU.")
                        : tr("The GPU did not return the stroke's paint; it was painted on the CPU."));
            },
            Qt::QueuedConnection);
    };
    return std::make_unique<PaintStrokeJob>(paint, m_channel, layer, m_viewport->sharedMesh(object),
                                            std::move(settings), camera, scene->sink, std::move(notice));
}

} // namespace cumadh::app
