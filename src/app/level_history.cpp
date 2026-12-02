// LevelController's history and sculpt layer plumbing (level_controller.h): the Edit
// menu's names of commands (commandText), layer commands run on the level worker
// (runLayerCommand), recording strokes, undo and redo on the worker (stepHistory) and
// the smoke tests' scripted edits (editActiveLevel). Split from level_controller.cpp,
// which keeps the level commands and the worker (M3 review F10).

#include "app/level_controller.h"

#include "app/paint_controller.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "core/undo/level_commands.h"
#include "core/undo/stroke_delta.h"
#include "core/undo/undo_stack.h"
#include "paint/paint_settings.h"
#include "sculpt/stroke_fixture.h"
#include "sculpt/stroke_worker.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cumadh::app {
namespace {

// What an object showed before an undo or redo, to tell afterwards whether its GPU
// buffers can be patched or must be uploaded again.
struct Shown {
    std::size_t level = 0;
    std::size_t levelCount = 0;
    uint64_t order = 0; // LevelBvh::orderId of the shown level, 0 without one
};

Shown shownOf(const MultiresMesh& mesh) {
    const LevelBvh* bvh = mesh.levelBvh(mesh.activeLevel());
    return {mesh.activeLevel(), mesh.levelCount(), bvh != nullptr ? bvh->orderId() : 0};
}

} // namespace

QString commandText(const Command& command) {
    // Core labels are English identifiers (TD-004); the Edit menu shows them translated.
    const std::string& label = command.label();
    if (const std::optional<sculpt::BrushKind> brush = sculpt::brushKindFromId(label)) {
        return LevelController::tr("%1 Stroke").arg(brushName(*brush)); // strokes: the brush id
    }
    if (const std::optional<paint::PaintBrushKind> brush = paint::paintBrushFromId(label)) {
        return LevelController::tr("%1 Stroke").arg(paintBrushTitle(*brush)); // paint strokes too
    }
    // Paint layer commands (paint/paint_layer_commands.h).
    static const std::pair<const char*, const char*> kPaint[] = {
        {"Add paint layer", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "New Paint Layer")},
        {"Delete paint layer", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Delete Paint Layer")},
        {"Duplicate paint layer", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Duplicate Paint Layer")},
        {"Merge paint layer down",
         QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Merge Paint Layer Down")},
        {"Move paint layer up", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Move Paint Layer Up")},
        {"Move paint layer down", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Move Paint Layer Down")},
        {"Rename paint layer", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Rename Paint Layer")},
        {"Show paint layer", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Show Paint Layer")},
        {"Hide paint layer", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Hide Paint Layer")},
        {"Lock paint layer", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Lock Paint Layer")},
        {"Unlock paint layer", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Unlock Paint Layer")},
        {"Paint layer opacity", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Paint Layer Opacity")},
        {"Paint layer blend mode",
         QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Paint Layer Blend Mode")},
        // Guide curves (core/undo/guide_commands.h, ADR-026).
        {"Draw guide curve", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Draw Guide Curve")},
        {"Erase guide curves", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Erase Guide Curves")},
        {"Clear guide curves", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Clear Guide Curves")},
    };
    for (const auto& [id, text] : kPaint) {
        if (label == id) {
            return LevelController::tr(text);
        }
    }
    if (label == "Add level") {
        return LevelController::tr("Add Level");
    }
    if (label == "Delete highest level") {
        return LevelController::tr("Delete Highest Level");
    }
    if (label == "Delete lower levels") {
        return LevelController::tr("Delete Lower Levels");
    }
    // Sculpt layer commands (core/undo/layer_commands.h).
    if (label == "Add layer") {
        return LevelController::tr("New Layer");
    }
    if (label == "Delete layer") {
        return LevelController::tr("Delete Layer");
    }
    if (label == "Duplicate layer") {
        return LevelController::tr("Duplicate Layer");
    }
    if (label == "Merge layer down") {
        return LevelController::tr("Merge Layer Down");
    }
    if (label == "Move layer up") {
        return LevelController::tr("Move Layer Up");
    }
    if (label == "Move layer down") {
        return LevelController::tr("Move Layer Down");
    }
    if (label == "Rename layer") {
        return LevelController::tr("Rename Layer");
    }
    if (label == "Layer opacity") {
        return LevelController::tr("Layer Opacity");
    }
    if (label == "Show layer") {
        return LevelController::tr("Show Layer");
    }
    if (label == "Hide layer") {
        return LevelController::tr("Hide Layer");
    }
    if (label == "Lock layer") {
        return LevelController::tr("Lock Layer");
    }
    if (label == "Unlock layer") {
        return LevelController::tr("Unlock Layer");
    }
    // Displacement Map -> Sculpt Layer (bake/displacement_layer.h, ADR-031).
    if (label == "Import displacement layer") {
        return LevelController::tr("Import Displacement Map as Layer");
    }
    // Freeze commands (core/undo/freeze_commands.h; the Freeze brush is a stroke above).
    if (label == "Invert freeze") {
        return LevelController::tr("Invert Freeze");
    }
    if (label == "Clear freeze") {
        return LevelController::tr("Clear Freeze");
    }
    if (label == "Freeze by curvature") {
        return LevelController::tr("Freeze by Curvature");
    }
    if (label == "Freeze border") {
        return LevelController::tr("Freeze Border");
    }
    // Auto UV and its painted controls (uv/uv_commands.h).
    static const std::pair<const char*, const char*> kUv[] = {
        {"Auto UV", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Auto UV")},
        {"Set UV protect", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Set UV Protect")},
        {"Set UV attract", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Set UV Attract")},
        {"Set UV seams", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Set UV Seams")},
        {"Set UV density", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Set UV Density")},
        {"Clear UV protect", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Clear UV Protect")},
        {"Clear UV attract", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Clear UV Attract")},
        {"Clear UV seams", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Clear UV Seams")},
        {"Clear UV density", QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Clear UV Density")},
        {"Load UV protect into freeze",
         QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Show UV Protect as Freeze")},
        {"Load UV attract into freeze",
         QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Show UV Attract as Freeze")},
        {"Load UV seams into freeze",
         QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Show UV Seams as Freeze")},
        {"Load UV density into freeze",
         QT_TRANSLATE_NOOP("cumadh::app::LevelController", "Show UV Density as Freeze")},
    };
    for (const auto& [id, text] : kUv) {
        if (label == id) {
            return LevelController::tr(text);
        }
    }
    if (label == "Remesh") { // remesh/remesh_command.h
        return LevelController::tr("Remesh");
    }
    return QString::fromStdString(label);
}

// ---- Whole-mesh commands --------------------------------------------------------------

void LevelController::runMeshCommand(std::size_t object, std::unique_ptr<Command> command, QString done,
                                     std::function<void(Command&)> applied, std::function<void(bool)> then) {
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (refuseWhileBusy() || !scene || object >= scene->objects.size() || !m_viewport->finishRenderJobs()) {
        if (then) {
            then(false);
        }
        return;
    }
    auto held = std::make_shared<std::unique_ptr<Command>>(std::move(command));
    auto ok = std::make_shared<bool>(false);
    // Like a layer command (runLayerCommand): the job shares the scene and the lock.
    runInBackground(
        [held, ok, scene, lock = m_viewport->sharedMeshLock()] {
            const std::lock_guard guard(*lock);
            *ok = (*held)->redo();
            return QString();
        },
        [this, held, ok, scene, object, done = std::move(done), applied = std::move(applied),
         then = std::move(then)](const QString& error) {
            if (!error.isEmpty()) {
                fail(error);
                if (then) {
                    then(false);
                }
                return;
            }
            if (!*ok || scene != m_viewport->sharedScene()) {
                setBusy(false);
                if (then) {
                    then(false);
                }
                return;
            }
            if (applied) {
                applied(**held);
            }
            const bool recorded = m_history.push(std::move(*held));
            uploadWhole(object, done, then, recorded); // the object's topology changed
        });
}

void LevelController::uploadWhole(std::size_t object, const QString& done,
                                  const std::function<void(bool)>& then, bool recorded) {
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    show(object, scene->objects[object].mesh.activeLevel(), [this, done, then, recorded] {
        emit message(done);
        if (then) {
            then(recorded);
        }
    });
}

// ---- Sculpt layers --------------------------------------------------------------------

void LevelController::runLayerCommand(std::size_t object, std::unique_ptr<Command> command, QString done,
                                      std::function<void(bool)> then) {
    const uint64_t requestedNs = sculpt::steadyNowNs(); // the latency counts from the request
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (refuseWhileBusy() || !scene || object >= scene->objects.size() || !m_viewport->finishRenderJobs()) {
        if (then) {
            then(false);
        }
        return;
    }
    auto held = std::make_shared<std::unique_ptr<Command>>(std::move(command));
    auto applied = std::make_shared<bool>(false);
    // A command that changes what the GPU buffers are made of (Auto UV's new UVs split the
    // display vertices anew; MeshChange::topology) or the shown level is uploaded whole,
    // as after such an undo (stepHistory), instead of patched.
    auto wholeUpload = std::make_shared<bool>(false);
    const Shown before = shownOf(scene->objects[object].mesh);
    // Like an undo job (stepHistory): the job shares the scene and the lock. It also
    // builds the patch, as the stroke worker does, so the UI thread never copies the
    // hundreds of thousands of vertices a layer can cover.
    runInBackground(
        [held, applied, wholeUpload, before, scene, object, requestedNs, lock = m_viewport->sharedMeshLock(),
         sink = m_viewport->patchSink(), paintFlush = m_paintFlush ? m_paintFlush() : nullptr] {
            const std::lock_guard guard(*lock);
            const uint64_t lockedNs = sculpt::steadyNowNs();
            if (!(*held)->redo()) {
                return QString(); // nothing changed
            }
            *applied = true;
            if (paintFlush) { // a paint layer command: its tiles to the GPU (none for sculpt)
                paintFlush(requestedNs);
            }
            const uint64_t appliedNs = sculpt::steadyNowNs();
            MultiresMesh& mesh = scene->objects[object].mesh;
            std::vector<MeshChange> changes;
            (*held)->collectChanges(changes);
            const Shown now = shownOf(mesh);
            *wholeUpload =
                now.level != before.level || now.levelCount != before.levelCount ||
                now.order != before.order ||
                std::any_of(changes.begin(), changes.end(), [](const MeshChange& c) { return c.topology; });
            if (*wholeUpload) {
                if (LevelBvh* bvh = mesh.levelBvh(mesh.activeLevel())) {
                    bvh->takeDirtyLeaves(); // uploaded whole instead
                }
                return QString();
            }
            std::size_t leafCount = 0;
            std::size_t patched = 0;
            if (LevelBvh* bvh = mesh.levelBvh(mesh.activeLevel())) {
                const std::vector<uint32_t> leaves = bvh->takeDirtyLeaves();
                if (!leaves.empty()) {
                    auto patch =
                        std::make_shared<const VertexPatch>(makeVertexPatch(mesh.active(), *bvh, leaves));
                    leafCount = leaves.size();
                    patched = patch->positions.size();
                    sink(object, std::move(patch), requestedNs);
                }
            }
            const auto ms = [](uint64_t from, uint64_t to) { return static_cast<double>(to - from) / 1e6; };
            const uint64_t endNs = sculpt::steadyNowNs();
            spdlog::log(
                ms(requestedNs, endNs) >= 50.0 ? spdlog::level::info : spdlog::level::debug,
                "Layer command '{}': started after {:.1f} ms, applied in {:.1f} ms, patch of {} leaves "
                "({} vertices) in {:.1f} ms",
                (*held)->label(), ms(requestedNs, lockedNs), ms(lockedNs, appliedNs), leafCount, patched,
                ms(appliedNs, endNs));
            return QString();
        },
        [this, held, applied, wholeUpload, scene, object, done = std::move(done),
         then = std::move(then)](const QString& error) {
            if (!error.isEmpty()) {
                fail(error);
                if (then) {
                    then(false);
                }
                return;
            }
            const bool recorded =
                *applied && scene == m_viewport->sharedScene() && m_history.push(std::move(*held));
            if (recorded && *wholeUpload) {
                uploadWhole(object, done, then, true);
                return;
            }
            setBusy(false);
            if (recorded) {
                emit message(done);
            }
            emit levelsChanged();
            emit historyChanged();
            if (then) {
                then(recorded);
            }
        });
}

// ---- History ----------------------------------------------------------------------

void LevelController::recordStroke(std::unique_ptr<Command> stroke) {
    // Strokes are refused while a command is lent (busy), so the stack takes it.
    if (!m_history.push(std::move(stroke))) {
        spdlog::error("A stroke finished while the history was busy; it cannot be undone");
    }
}

bool LevelController::canUndo() const {
    return !m_busy && !(m_strokeBusy && m_strokeBusy()) && m_history.canUndo();
}

bool LevelController::canRedo() const {
    return !m_busy && !(m_strokeBusy && m_strokeBusy()) && m_history.canRedo();
}

QString LevelController::undoText() const {
    return canUndo() ? tr("&Undo %1").arg(commandText(m_history.command(m_history.index() - 1)))
                     : tr("&Undo");
}

QString LevelController::redoText() const {
    return canRedo() ? tr("&Redo %1").arg(commandText(m_history.command(m_history.index()))) : tr("&Redo");
}

void LevelController::undo() { stepHistory(true); }

void LevelController::redo() { stepHistory(false); }

void LevelController::stepHistory(bool back) {
    if (refuseWhileBusy()) {
        return;
    }
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!scene || !(back ? m_history.canUndo() : m_history.canRedo())) {
        emit message(back ? tr("There is nothing to undo.") : tr("There is nothing to redo."));
        return;
    }
    if (!m_viewport->finishRenderJobs()) {
        return; // an upload may still read a level the command changes
    }
    auto before = std::make_shared<std::vector<Shown>>();
    for (const SceneObject& object : scene->objects) {
        before->push_back(shownOf(object.mesh));
    }
    // The stack lends the command; the worker runs that command alone and never touches
    // the stack, which refuses every change until finishStep() (undo_stack.h "Threads").
    Command* command = back ? m_history.beginUndo() : m_history.beginRedo();
    const QString text = commandText(*command);
    auto changes = std::make_shared<std::vector<MeshChange>>();
    auto applied = std::make_shared<bool>(false);
    // Shared, not borrowed: the job keeps the scene the command points into and the
    // lock alive whatever is destroyed meanwhile.
    runInBackground(
        [command, back, changes, applied, scene, lock = m_viewport->sharedMeshLock(),
         paintFlush = m_paintFlush ? m_paintFlush() : nullptr] {
            const std::lock_guard guard(*lock);
            if (back) {
                command->undo();
            } else if (!command->redo()) {
                return tr("The history could not be changed.");
            }
            *applied = true;
            if (paintFlush) { // a paint stroke or layer command: its tiles to the GPU
                paintFlush(0);
            }
            command->collectChanges(*changes);
            return QString();
        },
        [this, command, scene, before, changes, applied, back, text](const QString& error) {
            m_history.finishStep(*applied);
            if (*applied && m_historyStepHook) {
                m_historyStepHook(*command, back); // before a pending clear can free the command
            }
            if (m_clearWhenIdle) {
                m_clearWhenIdle = false;
                m_history.clear();
            }
            if (!error.isEmpty()) {
                fail(error);
                return;
            }
            if (scene != m_viewport->sharedScene()) {
                setBusy(false);
                return;
            }
            // Bring the GPU up to date: a patch where only the shown level's vertices
            // moved, a whole upload where the shown level or the levels changed.
            std::vector<std::size_t> uploads;
            for (std::size_t i = 0; i < scene->objects.size(); ++i) {
                MultiresMesh& mesh = scene->objects[i].mesh;
                bool touched = false;
                bool topology = false;
                for (const MeshChange& change : *changes) {
                    if (change.mesh == &mesh) {
                        touched = true;
                        topology = topology || change.topology;
                    }
                }
                if (!touched) {
                    continue;
                }
                const Shown now = shownOf(mesh);
                const Shown& was = (*before)[i];
                LevelBvh* bvh = mesh.levelBvh(mesh.activeLevel());
                if (topology || bvh == nullptr || now.level != was.level ||
                    now.levelCount != was.levelCount || now.order != was.order) {
                    if (bvh != nullptr) {
                        bvh->takeDirtyLeaves(); // uploaded whole instead
                    }
                    uploads.push_back(i);
                } else {
                    const std::vector<uint32_t> leaves = bvh->takeDirtyLeaves();
                    m_viewport->markDirty(i, mesh.activeLevel(), leaves);
                }
            }
            const QString done = back ? tr("Undid %1").arg(text) : tr("Redid %1").arg(text);
            if (uploads.empty()) {
                setBusy(false);
                emit message(done);
                emit levelsChanged();
                return;
            }
            // A command changes one object's levels; upload each changed one in turn.
            const std::size_t first = uploads.front();
            upload(first, scene->objects[first].mesh.activeLevel(), [this, done] { emit message(done); });
            for (std::size_t k = 1; k < uploads.size(); ++k) {
                m_viewport->showLevel(uploads[k], scene->objects[uploads[k]].mesh.activeLevel(),
                                      [](const QString&) {});
            }
        });
}

bool LevelController::editActiveLevel(
    const std::function<ScriptedEdit(const MultiresMesh&, std::size_t)>& edit) {
    std::size_t index = 0;
    MultiresMesh* mesh = targetMesh(&index);
    if (mesh == nullptr || refuseWhileBusy() || !m_viewport->finishRenderJobs()) {
        return false; // an upload may still read the level: do not write it
    }
    const std::size_t level = mesh->activeLevel();
    const ScriptedEdit change = edit(*mesh, level);
    StrokeRecorder recorder(*mesh);
    if (!recorder.beginStroke(level, change.layer)) {
        return false;
    }
    recorder.recordBefore(change.vertices);
    mesh->setPositions(level, change.vertices, change.positions, change.layer);
    if (std::unique_ptr<StrokeDelta> delta = recorder.endStroke("sculpt")) {
        recordStroke(std::move(delta));
    }
    show(index, level); // upload the edited level
    return true;
}

} // namespace cumadh::app
