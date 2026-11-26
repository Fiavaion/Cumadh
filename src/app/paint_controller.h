#pragma once

// Texture painting in the app (PRD M4 "Texture painting: diffuse/specular/gloss/bump/
// normal/reflection/emissive channels, paint layers with blend modes and opacity,
// projection brush, clone, dry brush, airbrush; paint uses same stroke pipeline and
// falloff curves", "UV-based painting at 4 k / 8 k; UDIM aware"; MUDBOX_PARITY §7 paint
// layers, §9 painting; ADR-019 as amended by the M4 paint slice).
//
// Paint mode: while it is on, a stroke in the viewport paints the target object's current
// channel and layer with the current paint brush instead of sculpting
// (StrokeController asks makeStroke() for a sculpt::WorkerStroke and runs it on the one
// stroke worker, ADR-011: the same sampler, steady stroke, spacing, pressure curves,
// falloff, stamp and stencil as sculpting, §4 "Falloff applies identically to sculpt and
// paint tools", §5 "Stencil modulates any sculpt or paint tool"). Choosing a paint brush
// turns paint mode on; choosing a sculpt brush (or the Paint Mode command again) turns it
// off. Turning it on also turns Lit Shading on, so the paint shows.
//
// Brushes (§9): Paint Brush, Airbrush, Dry Brush, Clone, Projection and Paint Erase, each
// with its own BrushPreset (Size, Strength, falloff, spacing, steady stroke, pressure
// curves, stamp), from paint::defaultPaintPreset. The colour (§9 "Colour picker, colour
// swatches") is linear; the picker shows sRGB. Each stroke's colour goes to the front of
// the swatch history (the last eight colours painted with). Projection paints the active
// stencil's image, placed where the stencil is (§9 "image stamp with screen-space
// projection"; the stencil then does not also mask the stroke). Clone copies from a UV
// offset; Dry Brush paints raised areas, over its depth.
//
// Channels and layers (§7, §9): per object, a paint::PaintDocument with a stack per
// channel. A channel is set up once (setupChannel: texture size 1 k-8 k, format, the UDIM
// tiles its mesh's UVs use) and starts with one layer; that set-up is not an undo step,
// like choosing a material. Every layer change after it is a command
// (paint/paint_layer_commands.h) run through LevelController::runLayerCommand: on the
// level worker under the mesh lock and onto the history, as sculpt layer commands are;
// refused while a stroke or another job runs. The current layer per (object, channel) is
// UI state, as for sculpt layers.
//
// Display: each channel that a material channel shows (paint_textures.h
// materialChannelOf) has GPU textures, which MaterialController puts in the object's
// material binding in place of a file texture (materialTiles). After every change the
// writer flushes the dirty composite tiles to them: the stroke worker per batch, the level
// worker after an undo, redo or layer command (LevelController::setPaintFlush), and the
// stroke worker sends everything again when a render thread starts again.
//
// Not here (docs/STATUS.md): Freeze does not mask paint and Mirror does not mirror paint
// strokes: MUDBOX_PARITY §3 lists Mirror among the sculpt tools' properties and §7 Freeze
// among sculpt features, and neither says paint follows them; Ptex (§9 should).

#include "core/material/material.h"
#include "core/math/vec.h"
#include "paint/blend_mode.h"
#include "paint/channel.h"
#include "paint/channel_stack.h"
#include "paint/paint_settings.h"
#include "paint/texture_format.h"
#include "render/pbr_pass.h"
#include "sculpt/brush_preset.h"

#include <QHash>
#include <QObject>
#include <QString>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace cumadh {
struct Camera;
class Command;
class WorkerPool;
} // namespace cumadh

namespace cumadh::sculpt {
class WorkerStroke;
struct StrokeStencil;
class AlphaImage;
} // namespace cumadh::sculpt

namespace cumadh::app {

class AlphaShelf;
class LevelController;
class PaintChannelTextures;
class MaterialController;
class StencilController;
class VulkanViewport;
struct PaintObject;

inline constexpr std::size_t kPaintBrushCount = 6;
inline constexpr std::size_t kSwatchCount = 8;

class PaintController final : public QObject {
    Q_OBJECT

  public:
    PaintController(VulkanViewport* viewport, LevelController* levels, MaterialController* materials,
                    QObject* parent);
    ~PaintController() override;

    // Where Projection takes its image (the stencil and its library); may stay null.
    void setStencilSource(StencilController* stencil, AlphaShelf* stencils) {
        m_stencil = stencil;
        m_stencils = stencils;
    }

    // ---- Mode and brushes ----
    bool paintMode() const { return m_paintMode; }
    void setPaintMode(bool on);
    paint::PaintBrushKind brush() const { return m_brush; }
    void setBrush(paint::PaintBrushKind brush); // turns paint mode on
    sculpt::BrushPreset& preset(paint::PaintBrushKind brush) {
        return m_presets[static_cast<std::size_t>(brush)];
    }
    const sculpt::BrushPreset& preset(paint::PaintBrushKind brush) const {
        return m_presets[static_cast<std::size_t>(brush)];
    }
    sculpt::BrushPreset& currentPreset() { return preset(m_brush); }
    const sculpt::BrushPreset& currentPreset() const { return preset(m_brush); }
    // The current paint brush's Size (screen pixels) and Strength (0-100), clamped as the
    // sculpt brushes' are (StrokeController::setSize), whether or not paint mode is on.
    void setSize(float pixels);
    void setStrength(float strength);

    // The brush colour, linear RGB, and the swatch history (newest first).
    Vec3 colour() const { return m_colour; }
    void setColour(Vec3 linear);
    const std::vector<Vec3>& swatches() const { return m_swatches; }
    // Dry Brush depth (a fraction of the dab radius) and Clone's UV offset.
    float dryDepth() const { return m_dryDepth; }
    void setDryDepth(float depth);
    Vec2 cloneOffset() const { return m_cloneOffset; }
    void setCloneOffset(Vec2 offset);

    // ---- Channels and layers of the target object ----
    paint::PaintChannel channel() const { return m_channel; }
    void setChannel(paint::PaintChannel channel);
    // The target object's stack of the current channel, or null (no object, or the
    // channel is not set up). Read only while no layer command runs.
    const paint::ChannelStack* stack() const;
    std::optional<std::size_t> targetObject() const;
    QString objectName() const;
    // The UDIM tiles the target's UVs use (empty: no UVs).
    std::vector<int> targetUdims() const;
    // Sets up the current channel of the target object (see above). False, with `error`,
    // when busy, without UVs, or the format or side is invalid.
    bool setupChannel(int side, const paint::TextureFormat& format, QString* error);

    uint32_t currentLayer() const;
    void setCurrentLayer(uint32_t id);
    void newLayer();
    void duplicateLayer();
    void deleteLayer();
    void mergeDown();
    void moveUp();
    void moveDown();
    void rename(uint32_t id, const QString& name);
    void setVisible(uint32_t id, bool visible);
    void setLocked(uint32_t id, bool locked);
    void setOpacity(uint32_t id, int percent); // 0..100
    void setBlendMode(uint32_t id, paint::BlendMode mode);

    // ---- For the stroke controller, materials, the level worker and the smoke tests ----
    // The paint stroke for a press on object `object` (see above), or null with the reason
    // in `refusal`. The colour goes to the swatch history.
    std::unique_ptr<sculpt::WorkerStroke> makeStroke(std::size_t object, const Camera& camera,
                                                     std::shared_ptr<const sculpt::AlphaImage> stampImage,
                                                     const sculpt::StrokeStencil& stencil, QString* refusal);
    // The live textures of object `object`'s painted channel feeding `channel`, or empty.
    std::vector<render::MaterialTextureTile> materialTiles(std::size_t object, MaterialChannel channel) const;
    // A function the level worker runs after a command, under the mesh lock: flushes every
    // object's dirty paint to the GPU (LevelController::setPaintFlush).
    std::function<void(uint64_t sourceNs)> flushForJob() const;
    // Object `object`'s paint, or null (the smoke and the benchmark).
    std::shared_ptr<PaintObject> paintObject(std::size_t object) const;

    // ---- The one owner of the scene's paint, for saving, export and loading ----
    // Object `object`'s paint document, or null if it has none: what a project save or an
    // export writes (the .cumadh format's "paint source"). Read it while no stroke or
    // command runs (LevelController::idle()); it is the live document, not a copy.
    const paint::PaintDocument* document(std::size_t object) const;
    // Makes `document` (a loaded project's) object `object`'s paint, replacing what it had,
    // gives its painted channels their GPU textures and sends their composites (on the
    // stroke worker, which recomposites every channel first). False, with `error`, when
    // busy or `object` is not in the scene. Not an undo step: a project load clears the
    // history.
    bool adoptDocument(std::size_t object, paint::PaintDocument document, QString* error);
    // Object `object`'s paint (documents, GPU textures and all) taken off it and `paint`
    // (one taken off before, or null) put on, returned as an opaque handle: what a remesh
    // removes and its undo gives back (ADR-024; the new mesh has no UVs). UI thread, while
    // no stroke or command runs; holds the mesh lock while it swaps.
    std::shared_ptr<void> swapPaint(std::size_t object, std::shared_ptr<void> paint);
    // Every scene object's document (null where it has none), in scene order: what a
    // project save or an export (ProjectController, ExportController) reads on its worker,
    // under the mesh lock. `owner` keeps them alive until the job ends, even if the scene
    // is replaced meanwhile (New, Open and Import are refused while such a job runs).
    struct SceneDocuments {
        std::vector<const paint::PaintDocument*> documents;
        std::shared_ptr<const void> owner;
    };
    SceneDocuments sceneDocuments() const;
    // A job for the stroke worker: StrokeController::runOnWorker (set by the main window).
    void setWorkerRunner(std::function<void(std::function<void()>)> runner) {
        m_runOnWorker = std::move(runner);
    }
    // GPU painting (ADR-023): on by default where the renderer can; `--paint-cpu` (main) turns
    // it off for the session, which keeps the CPU path for benchmarks and comparisons. Takes
    // effect for channels set up or loaded afterwards and when a renderer (re)starts.
    void setGpuPaintingAllowed(bool allowed) { m_gpuAllowed = allowed; }
    // Whether new strokes paint on the GPU.
    bool gpuPainting() const;
    // GPU strokes that went on on the CPU so far (the paint smoke expects none).
    int fallbacks() const { return m_fallbacks; }

  signals:
    void modeChanged(bool paintMode);
    void brushChanged(paint::PaintBrushKind brush);
    void settingsChanged(); // the current paint brush's Size or Strength
    void colourChanged();
    void swatchesChanged();
    // The target, its channel, its layers or the current layer may have changed.
    void layersChanged();
    void currentLayerChanged();
    void message(const QString& text);

  private:
    struct Scene;
    void onSceneChanged();
    void resendAll();
    // Puts `textures` in GPU mode if the renderer paints on the GPU.
    void useGpu(PaintChannelTextures& textures) const;
    std::shared_ptr<PaintObject> objectFor(std::size_t object) const;
    // The UDIM tiles object `object`'s UVs use.
    std::vector<int> udimsOf(std::size_t object) const;
    // The target's stack of the current channel and its index, or null with a message.
    paint::ChannelStack* targetStack(std::size_t* object);
    // The layer `id` (the current one when 0) of the target's stack, or 0 with a message.
    uint32_t layerOrCurrent(uint32_t id);
    void run(std::size_t object, std::unique_ptr<Command> command, const QString& done,
             std::optional<uint32_t> select = std::nullopt);
    void pushSwatch(Vec3 colour);
    std::shared_ptr<const paint::ProjectionImage> projectionImage(QString* refusal);

    VulkanViewport* m_viewport;
    LevelController* m_levels;
    MaterialController* m_materials;
    StencilController* m_stencil = nullptr;
    AlphaShelf* m_stencils = nullptr;
    std::function<void(std::function<void()>)> m_runOnWorker;

    bool m_paintMode = false;
    bool m_gpuAllowed = true;
    int m_fallbacks = 0;
    paint::PaintBrushKind m_brush = paint::PaintBrushKind::Paint;
    std::array<sculpt::BrushPreset, kPaintBrushCount> m_presets;
    Vec3 m_colour{0.8f, 0.2f, 0.1f};
    std::vector<Vec3> m_swatches;
    float m_dryDepth = 0.1f;
    Vec2 m_cloneOffset{0.1f, 0.0f};
    paint::PaintChannel m_channel = paint::PaintChannel::Diffuse;

    std::shared_ptr<Scene> m_scene; // per scene object; replaced with the scene
    std::map<std::pair<std::size_t, paint::PaintChannel>, uint32_t> m_current;
    QHash<QString, std::shared_ptr<const paint::ProjectionImage>> m_projectionImages;
};

// Paint brush and channel names for the UI ("Paint Brush", "Diffuse").
QString paintBrushTitle(paint::PaintBrushKind brush);
QString paintChannelTitle(paint::PaintChannel channel);

} // namespace cumadh::app
