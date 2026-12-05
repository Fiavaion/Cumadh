// MainWindow's project, export and map extraction commands (MUDBOX_PARITY §1 File menu, §6,
// §8 Ctrl+N / Ctrl+O / Ctrl+S, §12; PRD M4; ADR-020, ADR-021). Each is a QAction with a
// stable id registered with the hotkey system, so every shortcut is remappable.

#include "app/alpha_shelf.h"
#include "app/displacement_import_controller.h"
#include "app/export_controller.h"
#include "app/extract_maps_controller.h"
#include "app/hotkeys.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "app/remesh_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "io/starter_library.h"

#include <QAction>
#include <QDir>
#include <QKeySequence>
#include <QMenu>
#include <QMessageBox>
#include <QStatusBar>

#include <spdlog/spdlog.h>

#include <optional>
#include <string>

namespace cumadh::app {

// Fix request C-003, MUDBOX_PARITY §11 "Create menu: sphere, cube, plane, cylinder, basic
// head/body base meshes": File > New From Starter, the starter library's meshes
// (assets/starters, io/starter_library.h) in a submenu per kind (primitives, humans, animals),
// each opening with no file dialog. Each item's text is its accessible name (UI Automation
// reads it).
QMenu* MainWindow::createStarterMenu(QMenu* fileMenu) {
    auto* menu = new QMenu(tr("New From S&tarter"), fileMenu);
    menu->setObjectName(QStringLiteral("file.starterMenu"));
    std::string error;
    const std::optional<io::StarterLibrary> library = io::loadStarterLibrary(
        toPath(QDir(defaultAssetsDirectory()).filePath(QStringLiteral("starters"))), error);
    if (!library || library->entries.empty()) {
        spdlog::warn("No starter library: {}", error);
        QAction* none = menu->addAction(tr("No starter models found"));
        none->setEnabled(false);
        return menu;
    }
    const struct {
        io::StarterKind kind;
        QString title;
        QString objectName;
    } kinds[] = {
        {io::StarterKind::Primitive, tr("&Primitives"), QStringLiteral("file.starterMenu.primitives")},
        {io::StarterKind::Human, tr("&Humans"), QStringLiteral("file.starterMenu.humans")},
        {io::StarterKind::Animal, tr("&Animals"), QStringLiteral("file.starterMenu.animals")},
    };
    for (const auto& kind : kinds) {
        QMenu* submenu = nullptr; // made for the first entry of its kind: no empty submenus
        for (const io::StarterEntry& entry : library->entries) {
            if (entry.kind != kind.kind) {
                continue;
            }
            if (submenu == nullptr) {
                submenu = menu->addMenu(kind.title);
                submenu->setObjectName(kind.objectName);
            }
            QAction* action = addCommand(
                submenu, QStringLiteral("file.starter.") + QString::fromStdString(entry.id),
                QString::fromStdString(entry.name), QString(), QString::fromStdString(entry.description));
            const QString path = toQString(entry.file);
            connect(action, &QAction::triggered, this, [this, path] { openStarter(path); });
        }
    }
    return menu;
}

// A starter opens as Help > Start Tutorial opens its scene: it replaces the scene (unsaved
// changes are offered a save first, ADR-020) and is unmodified until the user's first change,
// an untitled project named after the model.
void MainWindow::openStarter(const QString& path) {
    if (!m_project->maybeSave([this, path] { openStarter(path); })) {
        return;
    }
    QString error;
    if (importMeshFile(path, &error)) {
        m_project->markUnmodified();
    } else {
        QMessageBox::warning(this, tr("New From Starter"), error);
    }
}

void MainWindow::createProjectCommands(QMenu* fileMenu) {
    const auto refusal = [this] { return sceneChangeRefused(); };
    m_project = new ProjectController(this, m_viewport, m_levels, m_materials, m_lighting, refusal);
    m_extractMaps = new ExtractMapsController(this, m_viewport, m_objectsDock, m_materials, refusal);
    m_export = new ExportController(this, m_viewport, m_materials, refusal);
    m_remesh = new RemeshController(this, m_viewport, m_objectsDock, m_levels, m_paint, refusal);
    // The one owner of the scene's paint (made with the View menu, before this): Save,
    // Open and Export use it (ADR-020 "Paint source").
    m_project->setPaint(m_paint);
    m_export->setPaint(m_paint);
    const auto status = [this](const QString& text) { statusBar()->showMessage(text, 15'000); };
    connect(m_project, &ProjectController::message, this, status);
    connect(m_extractMaps, &ExtractMapsController::message, this, status);
    connect(m_export, &ExportController::message, this, status);
    connect(m_remesh, &RemeshController::message, this, status);

    // New, Open, Open Recent, Save and Save As go above Import; Export below it.
    const auto portable = [](QKeySequence::StandardKey key) {
        return QKeySequence(key).toString(QKeySequence::PortableText);
    };
    QAction* newAction = addCommand(fileMenu, QStringLiteral("file.new"), tr("&New Project"),
                                    QStringLiteral("Ctrl+N"), tr("Start an empty project"));
    QAction* openAction = addCommand(fileMenu, QStringLiteral("file.open"), tr("&Open Project…"),
                                     QStringLiteral("Ctrl+O"), tr("Open a Cumadh project (.cumadh)"));
    QMenu* recent = new QMenu(tr("Open &Recent"), fileMenu);
    recent->setObjectName(QStringLiteral("file.recentMenu"));
    QAction* saveAction = addCommand(fileMenu, QStringLiteral("file.save"), tr("&Save Project"),
                                     QStringLiteral("Ctrl+S"), tr("Save the project to its file"));
    QAction* saveAsAction = addCommand(fileMenu, QStringLiteral("file.saveAs"), tr("Save Project &As…"),
                                       portable(QKeySequence::SaveAs), tr("Save the project to a new file"));
    QAction* exportAction =
        addCommand(fileMenu, QStringLiteral("file.export"), tr("&Export…"), QStringLiteral("Ctrl+E"),
                   tr("Export the models as OBJ or FBX with their maps and layers"));
    for (QAction* action : {newAction, openAction, saveAction, saveAsAction}) {
        fileMenu->removeAction(action);
        fileMenu->insertAction(m_importAction, action);
    }
    fileMenu->insertMenu(saveAction, recent);
    fileMenu->insertMenu(openAction, createStarterMenu(fileMenu));
    fileMenu->insertSeparator(m_importAction);
    fileMenu->removeAction(exportAction);
    const QList<QAction*> items = fileMenu->actions();
    const qsizetype afterImport = items.indexOf(m_importAction) + 1;
    fileMenu->insertAction(afterImport < items.size() ? items[afterImport] : nullptr, exportAction);
    connect(recent, &QMenu::aboutToShow, this, [this, recent] { m_project->fillRecentMenu(recent); });
    m_project->fillRecentMenu(recent); // so the submenu has items before it is first shown

    connect(newAction, &QAction::triggered, m_project, &ProjectController::newProject);
    connect(openAction, &QAction::triggered, m_project, &ProjectController::openWithDialog);
    connect(saveAction, &QAction::triggered, m_project, [this] { m_project->save(); });
    connect(saveAsAction, &QAction::triggered, m_project, [this] { m_project->saveAs(); });
    connect(exportAction, &QAction::triggered, m_export, &ExportController::showDialog);

    // MUDBOX_PARITY §6: Mudbox's UVs & Maps > Extract Texture Maps, here in the Mesh menu.
    m_meshMenu->addSeparator();
    QAction* extract =
        addCommand(m_meshMenu, QStringLiteral("mesh.extractMaps"), tr("E&xtract Texture Maps…"), QString(),
                   tr("Bake normal, displacement, vector displacement, ambient occlusion "
                      "and cavity maps from a higher level or another model"));
    connect(extract, &QAction::triggered, m_extractMaps, &ExtractMapsController::showDialog);
    // MUDBOX_PARITY §6 Displacement Map -> Sculpt Layer (ADR-031): the menu item beside it.
    m_displacementImport = new DisplacementImportController(this, m_viewport, m_levels, m_layerController,
                                                            m_meshMenu, m_hotkeys, refusal);
    connect(m_displacementImport, &DisplacementImportController::message, this, status);
    // Cumadh extension, PRD M5 (ADR-024): Mudbox has no remesher.
    QAction* remeshAction =
        addCommand(m_meshMenu, QStringLiteral("mesh.remesh"), tr("&Remesh (Beta)…"), QString(),
                   tr("Early beta: rebuild the model as an all-quad base mesh with new levels that keep its detail"));
    connect(remeshAction, &QAction::triggered, m_remesh, &RemeshController::showDialog);
    createGuideCommands(m_meshMenu); // the curves the remesher follows, beside it
}

} // namespace cumadh::app
