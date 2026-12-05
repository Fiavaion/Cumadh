#include "app/uv_controller.h"

#include "app/auto_uv_dialog.h"
#include "app/background_job.h"
#include "app/hotkeys.h"
#include "app/level_controller.h"
#include "app/paint_controller.h"
#include "app/symmetry_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"

#include <QAction>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QStringList>

#include <spdlog/spdlog.h>

#include <memory>
#include <mutex>
#include <utility>

namespace cumadh::app {
namespace {

// The sculpt mirror's axis, for the dialog's first Symmetry choice.
std::optional<int> mirrorAxis(SymmetryController::Choice choice) {
    using Choice = SymmetryController::Choice;
    switch (choice) {
    case Choice::WorldX:
    case Choice::LocalX:
    case Choice::Tangent: // the topological mirror is found on the X plane first
    case Choice::Topological: return 0;
    case Choice::WorldY:
    case Choice::LocalY: return 1;
    case Choice::WorldZ:
    case Choice::LocalZ: return 2;
    case Choice::Off: break;
    }
    return std::nullopt;
}

} // namespace

UvController::UvController(VulkanViewport* viewport, LevelController* levels, PaintController* paint,
                           SymmetryController* symmetry, QMenu* meshMenu, HotkeyManager* hotkeys,
                           QWidget* dialogParent, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_levels(levels), m_paint(paint), m_symmetry(symmetry),
      m_dialogParent(dialogParent) {
    QMenu* menu = meshMenu->addMenu(tr("U&V (Beta)"));
    std::vector<QAction*> actions;
    const auto addCommand = [hotkeys, &actions](QMenu* to, const QString& id, const QString& text,
                                                const QString& tip) {
        QAction* action = to->addAction(text);
        action->setObjectName(id);
        action->setStatusTip(tip);
        hotkeys->registerAction(action, QString()); // MUDBOX_PARITY §8 lists no keys for these
        actions.push_back(action);
        return action;
    };
    QAction* autoUv =
        addCommand(menu, QStringLiteral("uv.autoUnwrap"), tr("&Auto UV…"),
                   tr("Early beta: unwrap the current object's UVs automatically, with seams where they show "
                      "least, packed into UDIM tiles"));
    connect(autoUv, &QAction::triggered, this, &UvController::openAutoUv);
    menu->addSeparator();
    struct Mask {
        uv::UvMask mask;
        const char* id;
        QString menu;
        QString what;
    };
    const Mask masks[] = {
        {uv::UvMask::Protect, "protect", tr("&Protect"), tr("where seams must not run")},
        {uv::UvMask::Attract, "attract", tr("A&ttract"), tr("where seams should run")},
        {uv::UvMask::Seams, "seams", tr("&Seams"), tr("seams that must be cut, one path per stroke")},
        {uv::UvMask::Density, "density", tr("&Density"), tr("where the UVs get more texels")},
    };
    for (const Mask& mask : masks) {
        QMenu* sub = menu->addMenu(mask.menu);
        const QString id = QStringLiteral("uv.") + QLatin1String(mask.id);
        QAction* set = addCommand(sub, id + QStringLiteral(".setFromFreeze"), tr("&Set from Freeze"),
                                  tr("Store the shown level's frozen area as %1 for Auto UV").arg(mask.what));
        QAction* show = addCommand(sub, id + QStringLiteral(".showAsFreeze"), tr("Show as &Freeze"),
                                   tr("Freeze the base level where it is painted, to see and repaint it"));
        QAction* clearAction =
            addCommand(sub, id + QStringLiteral(".clear"), tr("&Clear"), tr("Remove this painted control"));
        const uv::UvMask which = mask.mask;
        connect(set, &QAction::triggered, this, [this, which] { setFromFreeze(which); });
        connect(show, &QAction::triggered, this, [this, which] { showAsFreeze(which); });
        connect(clearAction, &QAction::triggered, this, [this, which] { clear(which); });
    }
    connect(m_levels, &LevelController::busyChanged, this, [actions](bool busy) {
        for (QAction* action : actions) {
            action->setEnabled(!busy);
        }
    });
    m_confirm = [this](const QString& question) {
        return QMessageBox::question(m_dialogParent, tr("Auto UV"), question,
                                     QMessageBox::Yes | QMessageBox::Cancel,
                                     QMessageBox::Cancel) == QMessageBox::Yes;
    };
}

void UvController::shutDown() {
    if (m_job) {
        m_job->cancelAndWait();
    }
}

QString UvController::maskName(uv::UvMask mask) const {
    switch (mask) {
    case uv::UvMask::Protect: return tr("Protect");
    case uv::UvMask::Attract: return tr("Attract");
    case uv::UvMask::Density: return tr("Density");
    case uv::UvMask::Seams: break;
    }
    return tr("Seams");
}

QString UvController::controlsText() const {
    const std::optional<std::size_t> object = m_levels->targetObject();
    const Scene* scene = m_viewport->scene();
    if (!object || scene == nullptr || *object >= scene->objects.size()) {
        return {};
    }
    const SceneObject& target = scene->objects[*object];
    const std::size_t count = target.mesh.base().vertexCount();
    QStringList painted;
    for (const uv::UvMask mask :
         {uv::UvMask::Protect, uv::UvMask::Attract, uv::UvMask::Seams, uv::UvMask::Density}) {
        if (maskApplies(uv::maskOf(target.uvControls, mask), count)) {
            painted << maskName(mask);
        }
    }
    return painted.isEmpty()
               ? tr("No protect, attract, seam or density areas are painted (Mesh > UV, with the Freeze "
                    "brush).")
               : tr("Painted controls used: %1.").arg(painted.join(QStringLiteral(", ")));
}

void UvController::openAutoUv() {
    if (m_job) {
        emit message(tr("Auto UV is still running."));
        return;
    }
    if (m_levels->refuseWhileBusy()) {
        return; // a command may be changing the controls the dialog lists
    }
    const std::optional<std::size_t> object = m_levels->targetObject();
    const Scene* scene = m_viewport->scene();
    if (!object || scene == nullptr || *object >= scene->objects.size()) {
        emit message(tr("There is no object to unwrap."));
        return;
    }
    uv::UnwrapOptions options = m_options;
    if (!m_optionsChosen && m_symmetry != nullptr) {
        options.symmetryAxis = mirrorAxis(m_symmetry->choice());
    }
    AutoUvDialog dialog(QString::fromStdString(scene->objects[*object].name), options, controlsText(),
                        m_dialogParent);
    if (dialog.exec() == QDialog::Accepted) {
        autoUnwrap(dialog.options());
    }
}

void UvController::autoUnwrap(const uv::UnwrapOptions& options) {
    if (m_job) {
        emit message(tr("Auto UV is still running."));
        return;
    }
    if (m_levels->refuseWhileBusy()) {
        return; // a job or a stroke may be writing the mesh
    }
    const std::optional<std::size_t> object = m_levels->targetObject();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!object || !scene || *object >= scene->objects.size()) {
        emit message(tr("There is no object to unwrap."));
        return;
    }
    const QString name = QString::fromStdString(scene->objects[*object].name);
    // ADR-025: paint is kept, not transferred; say so before replacing the UVs under it.
    const paint::PaintDocument* document = m_paint != nullptr ? m_paint->document(*object) : nullptr;
    if (document != nullptr && !document->channels().empty()) {
        const QString question = tr("%1 has paint layers. They follow its current UVs, so after Auto UV they "
                                    "will no longer line up "
                                    "with the surface. The paint itself is kept as it is, and Edit > Undo "
                                    "puts the old UVs back so "
                                    "that it lines up again.\n\nUnwrap %1 anyway?")
                                     .arg(name);
        if (!m_confirm(question)) {
            emit message(tr("Auto UV cancelled: %1 keeps its UVs.").arg(name));
            return;
        }
    }
    // The job unwraps a copy of the base, so nothing it reads can change under it.
    auto base = std::make_shared<Mesh>();
    auto controls = std::make_shared<UvControls>();
    {
        const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
        if (!lock.owns_lock()) {
            emit message(tr("The mesh is being changed; try Auto UV again in a moment."));
            return;
        }
        const SceneObject& target = scene->objects[*object];
        base->positions = target.mesh.base().positions;
        base->faces = target.mesh.base().faces;
        base->corners = target.mesh.base().corners;
        *controls = target.uvControls;
    }
    m_options = options;
    m_optionsChosen = true;
    auto result = std::make_shared<uv::UnwrapResult>();
    m_job = BackgroundJob::start(
        m_dialogParent, tr("Auto UV"), tr("Unwrapping %1…").arg(name), true,
        [base, controls, options, result](JobProgress& progress) {
            *result = uv::unwrap(*base, *controls, options, [&progress](double fraction) {
                if (progress.report) {
                    progress.report(fraction);
                }
                return !progress.cancel.load();
            });
        },
        [this, scene, target = *object, name, options, result](const QString& failure) {
            m_job = nullptr;
            if (!failure.isEmpty()) {
                emit message(failure);
                return;
            }
            if (result->cancelled) {
                emit message(tr("Auto UV cancelled: %1 keeps its UVs.").arg(name));
                return;
            }
            if (!result->ok()) {
                spdlog::warn("Auto UV of '{}' failed: {}", name.toStdString(), result->error);
                static const char* const kAxes[] = {"X", "Y", "Z"};
                const QString text = options.symmetryAxis && result->error.rfind("no mirror symmetry", 0) == 0
                                         ? tr("Auto UV found no mirror symmetry in %1 across the %2 centre "
                                              "plane. Turn Symmetry "
                                              "off, or choose the axis the mesh is mirrored in.")
                                               .arg(name, QLatin1String(kAxes[*options.symmetryAxis]))
                                         : tr("Auto UV could not unwrap %1: %2")
                                               .arg(name, QString::fromStdString(result->error));
                emit message(text);
                auto* box = new QMessageBox(QMessageBox::Warning, tr("Auto UV"), text, QMessageBox::Ok,
                                            m_dialogParent);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->open();
                return;
            }
            if (scene != m_viewport->sharedScene() || target >= scene->objects.size()) {
                return; // a new scene arrived meanwhile
            }
            spdlog::info("Auto UV of '{}': {} charts on {} tile(s), {} mirrored and {} split faces, {:.2f} s",
                         name.toStdString(), result->charts, result->tilesUsed, result->mirroredFaces,
                         result->repairedFaces, result->seconds);
            if (!result->fallback.empty()) {
                spdlog::info("Auto UV of '{}' used xatlas's charts: few seams could not chart it ({})",
                             name.toStdString(), result->fallback);
            } else if (result->fallbackFaces > 0) {
                spdlog::info("Auto UV of '{}': {} faces few seams could not chart well got xatlas's charts",
                             name.toStdString(), result->fallbackFaces);
            }
            std::vector<Vec2> uvs = std::move(result->uvs);
            m_last = *result;
            //: %1 object, %2 "12 charts", %n UDIM tiles, %3 seconds
            const QString done = tr("Unwrapped %1: %2 on %n UDIM tile(s), in %3 s", nullptr,
                                    static_cast<int>(result->tilesUsed))
                                     .arg(name)
                                     .arg(tr("%Ln charts", nullptr, static_cast<int>(result->charts)))
                                     .arg(QLocale().toString(result->seconds, 'f', 1)) +
                                 (options.method == uv::UnwrapMethod::FewSeams &&
                                          (!result->fallback.empty() || result->fallbackFaces > 0)
                                      ? tr(" (parts few seams could not flatten well got more charts)")
                                      : QString());
            m_levels->runLayerCommand(
                target, std::make_unique<uv::AutoUvCommand>(scene->objects[target].mesh, std::move(uvs)),
                done, [this, name](bool applied) {
                    if (applied) {
                        emit uvsChanged();
                        emit unwrapped();
                    } else {
                        emit message(tr("Auto UV was not applied: %1 changed while it was being unwrapped.")
                                         .arg(name));
                    }
                });
        });
}

void UvController::runControl(std::unique_ptr<Command> command, const QString& done,
                              const QString& unchanged) {
    const std::optional<std::size_t> object = m_levels->targetObject();
    if (!command || !object) {
        emit message(unchanged);
        return;
    }
    m_levels->runLayerCommand(*object, std::move(command), done, [this, unchanged](bool applied) {
        if (applied) {
            emit uvsChanged();
        } else {
            emit message(unchanged);
        }
    });
}

void UvController::setFromFreeze(uv::UvMask mask) {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    const std::optional<std::size_t> object = m_levels->targetObject();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!object || !scene || *object >= scene->objects.size()) {
        emit message(tr("There is no object to work on."));
        return;
    }
    SceneObject& target = scene->objects[*object];
    std::vector<float> values;
    {
        const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
        if (!lock.owns_lock()) {
            emit message(tr("The mesh is being changed; try again in a moment."));
            return;
        }
        values = uv::maskFromFreeze(target.mesh, target.mesh.activeLevel());
    }
    const QString name = QString::fromStdString(target.name);
    if (values.empty()) {
        emit message(
            tr("Nothing is frozen on the shown level of %1: paint the area with the Freeze brush first.")
                .arg(name));
        return;
    }
    runControl(std::make_unique<uv::UvControlsCommand>(target.uvControls, mask, std::move(values), false),
               tr("Stored the frozen area of %1 as UV %2").arg(name, maskName(mask)),
               tr("UV %1 of %2 is already the frozen area.").arg(maskName(mask), name));
}

void UvController::showAsFreeze(uv::UvMask mask) {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    const std::optional<std::size_t> object = m_levels->targetObject();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!object || !scene || *object >= scene->objects.size()) {
        emit message(tr("There is no object to work on."));
        return;
    }
    SceneObject& target = scene->objects[*object];
    const QString name = QString::fromStdString(target.name);
    const std::vector<float>& values = uv::maskOf(target.uvControls, mask);
    if (!maskApplies(values, target.mesh.base().vertexCount())) {
        emit message(tr("No UV %1 is painted on %2.").arg(maskName(mask), name));
        return;
    }
    std::unique_ptr<Command> command;
    {
        const std::unique_lock<std::timed_mutex> lock = m_viewport->tryLockMeshes();
        if (!lock.owns_lock()) {
            emit message(tr("The mesh is being changed; try again in a moment."));
            return;
        }
        command = uv::loadMaskIntoFreeze(target.mesh, values, mask);
    }
    runControl(std::move(command),
               tr("Showing UV %1 of %2 as freeze on its base level").arg(maskName(mask), name),
               tr("The base level's freeze of %1 already shows its UV %2.").arg(name, maskName(mask)));
}

void UvController::clear(uv::UvMask mask) {
    if (m_levels->refuseWhileBusy()) {
        return;
    }
    const std::optional<std::size_t> object = m_levels->targetObject();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!object || !scene || *object >= scene->objects.size()) {
        emit message(tr("There is no object to work on."));
        return;
    }
    SceneObject& target = scene->objects[*object];
    const QString name = QString::fromStdString(target.name);
    runControl(std::make_unique<uv::UvControlsCommand>(target.uvControls, mask, std::vector<float>{}, true),
               tr("Cleared UV %1 of %2").arg(maskName(mask), name),
               tr("No UV %1 is painted on %2.").arg(maskName(mask), name));
}

} // namespace cumadh::app
