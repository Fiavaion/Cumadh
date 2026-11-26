#include "app/freeze_controller.h"

#include "app/hotkeys.h"
#include "app/level_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "core/undo/freeze_commands.h"

#include <QAction>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMenu>

#include <algorithm>
#include <memory>
#include <optional>

namespace cumadh::app {

FreezeController::FreezeController(VulkanViewport* viewport, LevelController* levels, QMenu* meshMenu,
                                   HotkeyManager* hotkeys, QWidget* dialogParent, QObject* parent)
    : QObject(parent), m_viewport(viewport), m_levels(levels), m_dialogParent(dialogParent) {
    QMenu* menu = meshMenu->addMenu(tr("&Freeze"));
    const auto addCommand = [menu, hotkeys](const char* id, const QString& text, const QString& tip) {
        QAction* action = menu->addAction(text);
        action->setObjectName(QLatin1String(id));
        action->setStatusTip(tip);
        hotkeys->registerAction(action, QString()); // §8 lists no keys for these
        return action;
    };
    QAction* invertAction = addCommand("freeze.invert", tr("&Invert Freeze"),
                                       tr("Freeze what is free and free what is frozen, on the shown level"));
    QAction* clearAction =
        addCommand("freeze.clear", tr("&Clear Freeze"), tr("Free every vertex of the shown level"));
    QAction* curvatureAction =
        addCommand("freeze.byCurvature", tr("Freeze by C&urvature…"),
                   tr("Freeze the parts of the shown level that curve more than a threshold you choose"));
    QAction* borderAction = addCommand("freeze.border", tr("Freeze &Border"),
                                       tr("Freeze the open border of the shown level, so it stays joined"));
    menu->addSeparator();
    m_showAction = addCommand("freeze.show", tr("&Show Freeze"),
                              tr("Show frozen areas tinted blue and striped (the overlay)"));
    m_showAction->setCheckable(true);
    m_showAction->setChecked(true);
    QAction* opacityAction = addCommand("freeze.overlayOpacity", tr("Freeze Overlay &Opacity…"),
                                        tr("Choose how strongly frozen areas are tinted and striped"));

    connect(invertAction, &QAction::triggered, this, &FreezeController::invert);
    connect(clearAction, &QAction::triggered, this, &FreezeController::clear);
    connect(curvatureAction, &QAction::triggered, this, [this] { freezeByCurvature(); });
    connect(borderAction, &QAction::triggered, this, &FreezeController::freezeBorder);
    connect(m_showAction, &QAction::toggled, this, &FreezeController::displayChanged);
    connect(opacityAction, &QAction::triggered, this, &FreezeController::askOpacity);
    connect(m_levels, &LevelController::busyChanged, this,
            [invertAction, clearAction, curvatureAction, borderAction](bool busy) {
                for (QAction* action : {invertAction, clearAction, curvatureAction, borderAction}) {
                    action->setEnabled(!busy);
                }
            });
}

bool FreezeController::showFreeze() const { return m_showAction->isChecked(); }

void FreezeController::setShowFreeze(bool show) { m_showAction->setChecked(show); }

void FreezeController::setOverlayOpacityPercent(int percent) {
    m_opacityPercent = std::clamp(percent, 0, 100);
    emit displayChanged();
}

void FreezeController::askOpacity() {
    bool ok = false;
    const int percent = QInputDialog::getInt(
        m_dialogParent, tr("Freeze Overlay Opacity"),
        tr("How strongly frozen areas are tinted and striped (0–100 %):"), m_opacityPercent, 0, 100, 5, &ok);
    if (ok) {
        setOverlayOpacityPercent(percent);
        if (!showFreeze()) {
            m_showAction->setChecked(true); // choosing an opacity means wanting to see it
        }
        emit message(tr("Freeze overlay opacity: %1 %").arg(percent));
    }
}

void FreezeController::run(FreezeOperation operation, double threshold, const QString& done) {
    if (m_levels->refuseWhileBusy()) {
        return; // a job may be writing the mesh: not even its level is read
    }
    const std::optional<std::size_t> object = m_levels->targetObject();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (!object || !scene || *object >= scene->objects.size()) {
        emit message(tr("There is no object to work on."));
        return;
    }
    MultiresMesh& mesh = scene->objects[*object].mesh;
    const std::size_t level = mesh.activeLevel();
    const QString name = QString::fromStdString(scene->objects[*object].name);
    m_levels->runLayerCommand(
        *object, std::make_unique<FreezeLevelCommand>(mesh, level, operation, static_cast<float>(threshold)),
        done.arg(name).arg(level), [this](bool applied) {
            if (!applied) {
                emit message(tr("Nothing to change: the freeze of the shown level is already like that."));
            }
        });
}

void FreezeController::invert() {
    run(FreezeOperation::Invert, 0.0, tr("Inverted the freeze of %1 at level %2"));
}

void FreezeController::clear() {
    run(FreezeOperation::Clear, 0.0, tr("Cleared the freeze of %1 at level %2"));
}

void FreezeController::freezeBorder() {
    run(FreezeOperation::Border, 0.0, tr("Froze the border of %1 at level %2"));
}

void FreezeController::freezeByCurvature() {
    // Not QInputDialog::getDouble(): its label does not wrap, and this explanation made the
    // dialog wider than a 1280-pixel screen (dialog_fit_checks.h).
    QInputDialog dialog(m_dialogParent);
    dialog.setWindowTitle(tr("Freeze by Curvature"));
    dialog.setLabelText(
        tr("Freeze every part of the shown level that curves at least this much. 1 is as curved as a sphere "
           "the size of the object, 10 as curved as one a tenth of its size; larger values freeze only "
           "sharper creases and ridges. What is frozen already stays frozen.\n\nRelative curvature:"));
    dialog.setInputMode(QInputDialog::DoubleInput);
    dialog.setDoubleRange(0.1, 1000.0);
    dialog.setDoubleDecimals(1);
    dialog.setDoubleStep(0.5);
    dialog.setDoubleValue(m_lastCurvature);
    if (auto* label = dialog.findChild<QLabel*>()) {
        label->setWordWrap(true);
        label->setMinimumWidth(label->fontMetrics().averageCharWidth() * 60);
    }
    if (dialog.exec() == QDialog::Accepted) {
        freezeByCurvature(dialog.doubleValue());
    }
}

void FreezeController::freezeByCurvature(double threshold) {
    m_lastCurvature = threshold;
    run(FreezeOperation::Curvature, threshold,
        tr("Froze %1 at level %2 where it curves at least %3")
            .arg(QStringLiteral("%1"), QStringLiteral("%2"), QLocale().toString(threshold, 'f', 1)));
}

} // namespace cumadh::app
