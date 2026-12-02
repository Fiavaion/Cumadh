#pragma once

// Auto UV in the app (PRD M5 "xatlas integration: auto unwrap, protect/attract painting,
// seam painting, symmetry unwrap, packing with margin, UDIM distribution, UV editor view";
// MUDBOX_PARITY §13: xatlas auto-UV supersedes Mudbox's Quick UV mapping dialog; ADR-025):
// the Mesh > UV menu.
//
//   Auto UV…        asks for the options (auto_uv_dialog.h), then unwraps the object the
//                   level commands act on (LevelController::targetObject). If the object
//                   has paint layers it first asks: the paint follows the old UVs, is kept
//                   as it is, and lines up again only after Edit > Undo (ADR-025: paint is
//                   not transferred to new UVs). The unwrap runs as a cancellable
//                   BackgroundJob with progress on a copy of the base mesh, then its result
//                   is applied as one undoable command (uv/uv_commands.h) on the level
//                   worker, which uploads the shown level again.
//   Protect, Attract, Seams, Density (one submenu each), painted with the Freeze brush:
//     Set from Freeze     the shown level's freeze mask becomes the control (base vertex v
//                         is vertex v of every level, so any level can be painted)
//     Show as Freeze      the control is loaded into the base level's freeze mask, to see
//                         it in the freeze overlay and paint it further
//     Clear               the control is removed
//   All are undoable commands on the history; every command is in the hotkey table without
//   a default key (MUDBOX_PARITY §8 lists none). Like every mesh job they are refused while
//   a stroke, level command, undo, redo or another unwrap runs.

#include "uv/unwrap.h"
#include "uv/uv_commands.h"

#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <optional>

class QMenu;
class QWidget;

namespace cumadh::app {

class BackgroundJob;
class HotkeyManager;
class LevelController;
class PaintController;
class SymmetryController;
class VulkanViewport;

class UvController final : public QObject {
    Q_OBJECT

  public:
    UvController(VulkanViewport* viewport, LevelController* levels, PaintController* paint,
                 SymmetryController* symmetry, QMenu* meshMenu, HotkeyManager* hotkeys, QWidget* dialogParent,
                 QObject* parent);

    // Cancels an unwrap job and waits for it (the main window, before its children go).
    void shutDown();
    bool busy() const { return m_job != nullptr; }

    // Asks for the options, then unwraps (see above).
    void openAutoUv();
    // Unwraps the target object with `options` (asking first if it has paint).
    void autoUnwrap(const uv::UnwrapOptions& options);
    // What answers "replace the UVs under this paint?" (default: a message box). For the
    // smoke test.
    void setConfirmation(std::function<bool(const QString& question)> confirm) {
        m_confirm = std::move(confirm);
    }
    // The last unwrap's result (charts, tiles, time), without its UVs.
    const std::optional<uv::UnwrapResult>& lastResult() const { return m_last; }
    // The options the dialog starts from (the last ones used).
    const uv::UnwrapOptions& options() const { return m_options; }

    void setFromFreeze(uv::UvMask mask);
    void showAsFreeze(uv::UvMask mask);
    void clear(uv::UvMask mask);
    // A sentence naming the controls painted on the target object.
    QString controlsText() const;

  signals:
    // UVs or controls of some object changed (the UV Layout panel redraws).
    void uvsChanged();
    // An Auto UV was applied (the main window brings the UV Layout panel forward).
    void unwrapped();
    void message(const QString& text);

  private:
    void runControl(std::unique_ptr<Command> command, const QString& done, const QString& unchanged);
    QString maskName(uv::UvMask mask) const;

    VulkanViewport* m_viewport;
    LevelController* m_levels;
    PaintController* m_paint;
    SymmetryController* m_symmetry;
    QWidget* m_dialogParent;
    std::function<bool(const QString&)> m_confirm;
    QPointer<BackgroundJob> m_job;
    uv::UnwrapOptions m_options;
    bool m_optionsChosen = false; // the dialog takes the sculpt mirror's axis until then
    std::optional<uv::UnwrapResult> m_last;
};

} // namespace cumadh::app
