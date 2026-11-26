#pragma once

// Sculpt layers in the app (MUDBOX_PARITY §7 "Sculpt layers"; PRD M3; ADR-013): which
// layer strokes go to, and the layer commands the Layers panel and menu run.
//
// Target: the object the level commands act on (LevelController::targetObject) at its
// shown level. Each (object, level) remembers its current layer, the one the panel
// highlights and strokes write; kBaseDetail, the default, is the level's base detail
// (the panel's "Base" row: sculpting with no layer, as in Mudbox). A stroke on another
// object (the one under the cursor) writes that object's current layer for its level.
// The current layer is UI state, not part of the mesh and not undoable, like a
// selection; when it no longer exists (deleted, or undone away) the base detail is
// current again.
//
// Every change of the layers is a command (core/undo/layer_commands.h) run through
// LevelController::runLayerCommand: on the level worker under the mesh lock, then on
// the history (Edit > Undo names it). So, like every mesh job (ADR-011), layer commands
// are refused while a stroke, level command, undo or redo runs, and strokes are refused
// while a layer command runs. Layers exist above the base only (sculpt_layers.h): at
// level 0 the commands say so and do nothing.

#include <QObject>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace cumadh {
class Command;
class MultiresMesh;
struct LayerStack;
} // namespace cumadh

namespace cumadh::app {

class LevelController;
class VulkanViewport;

class LayerController final : public QObject {
    Q_OBJECT

  public:
    LayerController(VulkanViewport* viewport, LevelController* levels, QObject* parent);

    // The target object's shown level and its layers; null without an object. Read
    // only while no layer command runs (LevelController::busy()).
    const LayerStack* layers() const;
    std::size_t level() const;
    QString objectName() const;
    // The target's current layer (kBaseDetail: the base detail), and choosing it.
    uint32_t currentLayer() const;
    void setCurrentLayer(uint32_t id);

    // The commands (MUDBOX_PARITY §7): on the current layer unless an id is given.
    void newLayer();
    void duplicateLayer();
    void deleteLayer();
    void mergeDown();
    void moveUp();
    void moveDown();
    void rename(uint32_t id, const QString& name);
    void setVisible(uint32_t id, bool visible);
    void setLocked(uint32_t id, bool locked);
    // `percent` from -100 to 100 (§7 "opacity -100..100 (negative inverts)").
    void setOpacity(uint32_t id, int percent);
    void toggleVisible();
    void toggleLocked();

    // The layer a stroke on object `object` (at its shown level) writes, or nullopt with
    // the reason in `refusal` (a locked, hidden or transparent layer).
    std::optional<uint32_t> strokeLayer(std::size_t object, QString* refusal) const;

  signals:
    // The target, its level, its layers or the current layer may have changed.
    void layersChanged();
    // setCurrentLayer() chose another layer (nothing else changed).
    void currentLayerChanged();
    void message(const QString& text);

  private:
    using Key = std::pair<const MultiresMesh*, std::size_t>;
    // The target's mesh and object index, or null.
    MultiresMesh* target(std::size_t* object) const;
    // The current layer of `mesh` at `level`, kBaseDetail if it is gone.
    uint32_t currentOf(const MultiresMesh& mesh, std::size_t level) const;
    // Runs `command` on the target, then makes `select` (if given) current.
    void run(std::size_t object, std::unique_ptr<Command> command, const QString& done,
             std::optional<uint32_t> select = std::nullopt);
    // Target, level and layer for a command on an existing layer, or false with a message.
    bool layerTarget(std::size_t* object, MultiresMesh** mesh, uint32_t* id, bool allowBase = false);
    QString layerName(const MultiresMesh& mesh, std::size_t level, uint32_t id) const;

    VulkanViewport* m_viewport;
    LevelController* m_levels;
    std::map<Key, uint32_t> m_current;
};

} // namespace cumadh::app
