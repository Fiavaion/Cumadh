#include "app/smoke_project.h"
#include "app/autosave_controller.h"

#include "app/background_job.h"
#include "app/displacement_import_controller.h"
#include "app/displacement_import_dialog.h"
#include "app/export_controller.h"
#include "app/extract_maps_controller.h"
#include "app/layer_controller.h"
#include "app/level_controller.h"
#include "app/lighting_controller.h"
#include "app/main_window.h"
#include "app/material_controller.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "app/recovery.h"
#include "app/smoke_project_checks.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/scene/scene.h"
#include "core/undo/layer_commands.h"
#include "io/export/export_scene.h"
#include "io/fbx.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QPushButton>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

namespace cumadh::app {

namespace {

constexpr int kTickMs = 50;
constexpr int kStepTicks = 60'000 / kTickMs;
const QString kWait = QStringLiteral("wait");

// An n x n grid of quads over [0, 1]^2 at z = 0, UVs (x, y).
Mesh makeGrid(uint32_t n) {
    Mesh mesh;
    for (uint32_t j = 0; j <= n; ++j) {
        for (uint32_t i = 0; i <= n; ++i) {
            mesh.positions.push_back({static_cast<float>(i) / static_cast<float>(n),
                                      static_cast<float>(j) / static_cast<float>(n), 0.0f});
        }
    }
    for (uint32_t j = 0; j < n; ++j) {
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t corners[4] = {j * (n + 1) + i, j * (n + 1) + i + 1, (j + 1) * (n + 1) + i + 1,
                                         (j + 1) * (n + 1) + i};
            mesh.addFace({corners[0], corners[1], corners[2], corners[3]});
            for (const uint32_t v : corners) {
                mesh.uvs.push_back({mesh.positions[v].x, mesh.positions[v].y});
            }
        }
    }
    return mesh;
}

// Raises every third vertex of `level` by a bump into `layer`.
bool raise(MultiresMesh& mesh, std::size_t level, uint32_t layer, float height) {
    std::vector<uint32_t> vertices;
    std::vector<Vec3> positions;
    const Mesh& m = mesh.level(level);
    for (uint32_t v = 0; v < m.vertexCount(); v += 3) {
        const Vec3 p = m.positions[v];
        vertices.push_back(v);
        positions.push_back(p + Vec3{0.0f, 0.0f, height * std::sin(6.0f * p.x) * std::cos(5.0f * p.y)});
    }
    return mesh.setPositions(level, vertices, positions, layer);
}

template <typename T>
bool sameBits(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

// Every stored array of every level of two meshes, by bits.
QString compareMeshes(const MultiresMesh& a, const MultiresMesh& b) {
    if (a.levelCount() != b.levelCount() || a.activeLevel() != b.activeLevel()) {
        return QStringLiteral("levels %1/%2, active %3/%4")
            .arg(a.levelCount())
            .arg(b.levelCount())
            .arg(a.activeLevel())
            .arg(b.activeLevel());
    }
    for (std::size_t k = 0; k < a.levelCount(); ++k) {
        const MultiresLevel& la = a.levelData(k);
        const MultiresLevel& lb = b.levelData(k);
        if (!sameBits(la.mesh->positions, lb.mesh->positions) || !sameBits(la.detail, lb.detail) ||
            !sameBits(la.mesh->freeze, lb.mesh->freeze) || !sameBits(la.mesh->uvs, lb.mesh->uvs) ||
            la.layers.layers.size() != lb.layers.layers.size()) {
            return QStringLiteral("level %1 differs").arg(k);
        }
        for (std::size_t i = 0; i < la.layers.layers.size(); ++i) {
            const SculptLayer& x = la.layers.layers[i];
            const SculptLayer& y = lb.layers.layers[i];
            for (uint32_t v = 0; v < x.offsets.vertexCount(); ++v) {
                const Vec3 p = x.offsets.at(v);
                const Vec3 q = y.offsets.at(v);
                if (std::memcmp(&p, &q, sizeof(Vec3)) != 0 || x.name != y.name || x.opacity != y.opacity) {
                    return QStringLiteral("layer %1 of level %2 differs").arg(i).arg(k);
                }
            }
        }
    }
    return {};
}

QString nameOf(QWidget* widget) {
    return widget->objectName().isEmpty() ? widget->metaObject()->className() : widget->objectName();
}

QChar mnemonicOf(const QString& text) {
    for (qsizetype i = 0; i + 1 < text.size(); ++i) {
        if (text[i] == QLatin1Char('&')) {
            if (text[i + 1] == QLatin1Char('&')) {
                ++i;
                continue;
            }
            return text[i + 1].toLower();
        }
    }
    return {};
}

} // namespace

QString checkDialogKeyboard(QWidget* dialog) {
    QStringList problems;
    QSet<QWidget*> chain;
    QWidget* walk = dialog;
    for (int i = 0; i < 2000; ++i) {
        walk = walk->nextInFocusChain();
        if (walk == dialog) {
            break;
        }
        chain.insert(walk);
    }
    QMap<QChar, QStringList> mnemonics;
    const QList<QLabel*> labels = dialog->findChildren<QLabel*>();
    for (QWidget* control : dialog->findChildren<QWidget*>()) {
        const bool input = qobject_cast<QAbstractButton*>(control) != nullptr ||
                           qobject_cast<QComboBox*>(control) != nullptr ||
                           qobject_cast<QAbstractSpinBox*>(control) != nullptr ||
                           qobject_cast<QLineEdit*>(control) != nullptr;
        QWidget* parent = control->parentWidget();
        const bool part = parent != nullptr && (qobject_cast<QAbstractSpinBox*>(parent) != nullptr ||
                                                qobject_cast<QComboBox*>(parent) != nullptr);
        if (!input || part || !control->isVisibleTo(dialog)) {
            continue;
        }
        if (!(control->focusPolicy() & Qt::TabFocus) || !chain.contains(control)) {
            problems << QStringLiteral("%1 is not a Tab stop").arg(nameOf(control));
        }
        QString name = control->accessibleName();
        if (auto* button = qobject_cast<QAbstractButton*>(control); name.isEmpty() && button != nullptr) {
            name = button->text();
        }
        for (QLabel* label : labels) {
            if (label->buddy() == control && name.isEmpty()) {
                name = label->text();
            }
        }
        if (name.isEmpty()) {
            problems << QStringLiteral("%1 has no name").arg(nameOf(control));
        }
        if (auto* button = qobject_cast<QAbstractButton*>(control); button != nullptr) {
            if (const QChar key = mnemonicOf(button->text()); !key.isNull()) {
                mnemonics[key] << button->text();
            }
        }
    }
    for (QLabel* label : labels) {
        if (label->buddy() != nullptr) {
            if (const QChar key = mnemonicOf(label->text()); !key.isNull()) {
                mnemonics[key] << label->text();
            }
        }
    }
    for (auto it = mnemonics.cbegin(); it != mnemonics.cend(); ++it) {
        if (it.value().size() > 1) {
            problems << QStringLiteral("Alt+%1 is used by %2")
                            .arg(it.key(), it.value().join(QStringLiteral(", ")));
        }
    }
    return problems.join(QStringLiteral("; "));
}

ProjectSmokeTest::ProjectSmokeTest(MainWindow* window, QString outputDirectory)
    : m_window(window), m_outputDirectory(std::move(outputDirectory)) {
    m_timer.setInterval(kTickMs);
    connect(&m_timer, &QTimer::timeout, this, &ProjectSmokeTest::tick);
    connect(window->project(), &ProjectController::saved, this, [this](bool ok, const QString& text) {
        m_saved = ok ? 1 : 0;
        m_lastMessage = text;
    });
    connect(window->project(), &ProjectController::opened, this, [this](bool ok, const QString& text) {
        m_opened = ok ? 1 : 0;
        m_lastMessage = text;
    });
    connect(window->extractMaps(), &ExtractMapsController::finished, this,
            [this](bool ok, const QString& text) {
                m_extracted = ok ? 1 : 0;
                m_lastMessage = text;
            });
    connect(window->exporter(), &ExportController::finished, this, [this](bool ok, const QString& text) {
        m_exported = ok ? 1 : 0;
        m_lastMessage = text;
    });
    connect(window->displacementImport(), &DisplacementImportController::finished, this,
            [this](bool ok, const QString& text) {
                m_imported = ok ? 1 : 0;
                m_lastMessage = text;
            });
    // An autosave of the smoke's own (scripted runs have none), in its temporary folder, so
    // step 6 can ask for one while the import job runs: it must be deferred (ADR-028, ADR-031).
    m_session = std::make_unique<RecoverySession>(m_folder.filePath(QStringLiteral("profile")));
    m_autosave = std::make_unique<AutosaveController>(
        nullptr, window->viewport(), window->project(), window->levels(), window->materials(),
        window->lighting(), m_session.get(), [window] { return window->sceneChangeRefused(); });
    m_autosave->setIntervalForTesting(3'600'000); // on, but only autosaveNow() below takes one
}

ProjectSmokeTest::~ProjectSmokeTest() = default;

void ProjectSmokeTest::start() {
    if (!m_folder.isValid()) {
        finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, no temporary folder"));
        return;
    }
    MultiresMesh mesh(makeGrid(6));
    for (int i = 0; i < 2; ++i) {
        if (mesh.addLevel().status != AddLevelStatus::Added) {
            finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, cannot add a level"));
            return;
        }
    }
    AddLayerCommand layer(mesh, 2, "Detail");
    const std::vector<uint32_t> frozen = {0, 5, 10};
    const std::vector<float> values = {1.0f, 0.5f, 1.0f};
    if (!raise(mesh, 2, kBaseDetail, 0.05f) || !layer.redo() || !raise(mesh, 2, layer.id(), 0.02f) ||
        !mesh.setFreeze(0, frozen, values)) {
        finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, cannot sculpt the grid"));
        return;
    }
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"grid", std::move(mesh), true});
    m_original = std::make_shared<Scene>(*scene);
    QString error;
    if (!m_window->viewport()->setScene(scene, &error)) {
        finish(SmokeResult::ImportFailed, QStringLiteral("FAIL, the grid could not be shown: %1").arg(error));
        return;
    }
    buildSteps();
    m_timer.start();
}

void ProjectSmokeTest::buildSteps() {
    ProjectController* project = m_window->project();
    MaterialController* materials = m_window->materials();
    const QString path = m_folder.filePath(QStringLiteral("grid.cumadh"));
    Material skin = defaultMaterial();
    skin.name = "Skin";
    skin.channel(MaterialChannel::Diffuse).value = Vec3{0.7f, 0.4f, 0.3f};
    LightRig rig = defaultLightRig();
    rig.exposure = 0.5f;

    m_steps.push_back({QStringLiteral("save"),
                       [=, this] {
                           materials->setMaterialOf(0, skin);
                           m_window->lighting()->setRig(rig);
                           m_window->viewport()->camera().yaw = 0.4f;
                           m_window->viewport()->storeBookmark(2); // saved with the project
                           m_window->viewport()->notifyCameraChanged();
                           if (!project->isModified() || !m_window->isWindowModified()) {
                               m_lastMessage = QStringLiteral("a new scene is not marked modified");
                               m_saved = 0;
                               return;
                           }
                           project->saveTo(path);
                       },
                       [=, this]() -> QString {
                           if (m_saved < 0) {
                               return kWait;
                           }
                           if (m_saved == 0) {
                               return m_lastMessage;
                           }
                           if (project->isModified() || m_window->isWindowModified()) {
                               return QStringLiteral("still modified after saving");
                           }
                           if (project->recentFiles().value(0) != QFileInfo(path).absoluteFilePath()) {
                               return QStringLiteral("the file is not first in Open Recent");
                           }
                           return {};
                       }});
    m_steps.push_back({QStringLiteral("a material change marks the project modified"),
                       [=] {
                           Material changed = skin;
                           changed.channel(MaterialChannel::Gloss).value = Vec3{0.9f, 0.9f, 0.9f};
                           materials->setMaterialOf(0, changed);
                       },
                       [=]() -> QString {
                           return project->isModified() ? QString() : QStringLiteral("not marked modified");
                       }});
    m_steps.push_back({QStringLiteral("open is refused while a level job runs (B2)"),
                       [=, this] {
                           m_window->levels()->addLevel();
                           if (!m_window->levels()->busy()) {
                               m_lastMessage = QStringLiteral("adding a level did not start a job");
                               m_opened = 2;
                               return;
                           }
                           project->open(path);
                       },
                       [=, this]() -> QString {
                           if (m_opened != 0) {
                               return m_opened == 2 ? m_lastMessage : QStringLiteral("open was not refused");
                           }
                           if (m_window->levels()->busy()) {
                               return kWait;
                           }
                           m_opened = -1;
                           return {};
                       }});
    m_steps.push_back({QStringLiteral("open brings everything back"),
                       [=, this] {
                           // Stored after the save: not the file's, so the open must clear it.
                           m_window->viewport()->storeBookmark(5);
                           project->open(path);
                       },
                       [=, this]() -> QString {
                           if (m_opened < 0) {
                               return kWait;
                           }
                           if (m_opened == 0) {
                               return m_lastMessage;
                           }
                           const Scene* scene = m_window->viewport()->scene();
                           if (scene == nullptr || scene->objects.size() != 1) {
                               return QStringLiteral("the scene did not come back");
                           }
                           if (const QString diff =
                                   compareMeshes(m_original->objects[0].mesh, scene->objects[0].mesh);
                               !diff.isEmpty()) {
                               return diff;
                           }
                           if (!(materials->materialOf(0) == skin)) {
                               return QStringLiteral("the material is not the saved one");
                           }
                           if (!(m_window->lighting()->rig() == rig)) {
                               return QStringLiteral("the light rig is not the saved one");
                           }
                           if (m_window->viewport()->camera().yaw != 0.4f) {
                               return QStringLiteral("the camera is not the saved one");
                           }
                           const CameraBookmarks& bookmarks = m_window->viewport()->bookmarks();
                           if (!bookmarks.isStored(2) || bookmarks.isStored(5)) {
                               return QStringLiteral("the camera bookmarks are not the saved ones");
                           }
                           if (project->isModified()) {
                               return QStringLiteral("modified right after opening");
                           }
                           return {};
                       }});
    // M4 review B1: the open is bounded by the levels' memory budget before anything is
    // built, and a job thread that runs out of memory reports it instead of ending the app.
    m_steps.push_back({QStringLiteral("an open over the memory budget is refused"),
                       [=, this] {
                           m_opened = -1;
                           m_window->levels()->setBudgetOverride(MemoryBudget{uint64_t{1} << 14, 0});
                           project->open(path);
                       },
                       [=, this]() -> QString {
                           if (m_opened < 0) {
                               return kWait;
                           }
                           m_window->levels()->setBudgetOverride(std::nullopt);
                           if (m_opened != 0 ||
                               !m_lastMessage.contains(QStringLiteral("of memory to open"))) {
                               return QStringLiteral("not refused by the budget: %1").arg(m_lastMessage);
                           }
                           const Scene* scene = m_window->viewport()->scene();
                           if (scene == nullptr || scene->objects.size() != 1) {
                               return QStringLiteral("the refused open changed the scene");
                           }
                           return closeOpenFailureBox(m_window, QStringLiteral("enough free memory"));
                       }});
    // QA 2026-10: a damaged file left only a terse status-bar message ("zip error -107").
    m_steps.push_back({QStringLiteral("a damaged project is refused in plain words"),
                       [=, this] {
                           m_opened = -1;
                           const QString damaged = m_folder.filePath(QStringLiteral("damaged.cumadh"));
                           QFile in(path);
                           QFile out(damaged);
                           if (in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly)) {
                               out.write(in.read(in.size() / 2)); // cut short, as by a failed copy
                           }
                           out.close();
                           project->open(damaged);
                       },
                       [=, this]() -> QString {
                           if (m_opened < 0) {
                               return kWait;
                           }
                           if (m_opened != 0) {
                               return QStringLiteral("a file cut in half opened");
                           }
                           const Scene* scene = m_window->viewport()->scene();
                           if (scene == nullptr || scene->objects.size() != 1 ||
                               QFileInfo(project->currentPath()) != QFileInfo(path)) {
                               return QStringLiteral("the refused open changed the scene or its file");
                           }
                           return closeOpenFailureBox(m_window, QStringLiteral("damaged or incomplete"));
                       }});
    m_steps.push_back({QStringLiteral("a missing project says it cannot be found"), [] {},
                       [=, this] { return checkMissingProject(m_window, project, m_folder.path(), path); }});
    m_steps.push_back({QStringLiteral("a job that runs out of memory reports it"),
                       [this] {
                           m_jobFailure.clear();
                           BackgroundJob::start(
                               m_window, QStringLiteral("smoke"), QStringLiteral("smoke"), false,
                               [](JobProgress&) { throw std::bad_alloc(); },
                               [this](const QString& failure) { m_jobFailure = failure; });
                       },
                       [this]() -> QString {
                           if (m_jobFailure.isNull()) {
                               return kWait;
                           }
                           const QString expected = BackgroundJob::failureText(
                               ThreadFailure{ThreadFailure::Kind::OutOfMemory, {}});
                           return m_jobFailure == expected
                                      ? QString()
                                      : QStringLiteral("the job reported '%1'").arg(m_jobFailure);
                       }});
    m_steps.push_back(
        {QStringLiteral("extract maps"),
         [=, this] {
             ExtractRequest request;
             request.targetObject = 0;
             request.targetLevel = 0;
             request.sourceLevel = 2;
             request.settings.width = request.settings.height = 512;
             bake::MapRequest normal;
             normal.kind = bake::MapKind::TangentNormal;
             bake::MapRequest displacement;
             displacement.kind = bake::MapKind::Displacement;
             displacement.normalise = true;
             request.settings.maps = {normal, displacement};
             request.depth = MapDepth::Bits16;
             request.format = MapFormat::Png;
             request.folder = m_folder.filePath(QStringLiteral("maps"));
             request.baseName = QStringLiteral("grid");
             m_window->extractMaps()->run(request);
         },
         [=, this]() -> QString {
             if (m_extracted < 0) {
                 return kWait;
             }
             if (m_extracted == 0) {
                 return m_lastMessage;
             }
             const QDir maps(m_folder.filePath(QStringLiteral("maps")));
             for (const QString& file : {QStringLiteral("grid_normal_tangent.1001.png"),
                                         QStringLiteral("grid_displacement.1001.png")}) {
                 if (!QFileInfo::exists(maps.filePath(file))) {
                     return QStringLiteral("%1 was not written").arg(file);
                 }
             }
             const std::string texture = materials->materialOf(0).channel(MaterialChannel::Normal).texture;
             if (!QString::fromStdString(texture).endsWith(QStringLiteral("grid_normal_tangent.1001.png"))) {
                 return QStringLiteral("the normal map is not on the material");
             }
             return {};
         }});
    addImportSteps();
    m_steps.push_back({QStringLiteral("export FBX"),
                       [=, this] {
                           io::ExportOptions options;
                           options.path = toPath(m_folder.filePath(QStringLiteral("grid.fbx")));
                           m_window->exporter()->run(options);
                       },
                       [=, this]() -> QString {
                           if (m_exported < 0) {
                               return kWait;
                           }
                           if (m_exported == 0) {
                               return m_lastMessage;
                           }
                           const io::SceneReadResult read =
                               io::loadFbxFile(toPath(m_folder.filePath(QStringLiteral("grid.fbx"))));
                           const Scene* scene = m_window->viewport()->scene();
                           if (!read.ok() || read.scene.objects.size() != 1 ||
                               read.scene.objects[0].mesh.base().vertexCount() !=
                                   scene->objects[0].mesh.active().vertexCount()) {
                               return QStringLiteral("the FBX does not read back with the shown level");
                           }
                           return {};
                       }});
    m_steps.push_back(
        {QStringLiteral("dialogs work from the keyboard"), [] {},
         [this]() -> QString {
             std::vector<ExtractObject> objects = {{QStringLiteral("grid"), 3, 2, true}};
             ExtractMapsDialog extract(objects, 0, m_folder.path(), m_window);
             extract.show();
             QString problems = checkDialogKeyboard(&extract);
             extract.reject();
             ExportDialog exporter(m_folder.filePath(QStringLiteral("x.obj")), 2, m_window);
             exporter.show();
             const QString more = checkDialogKeyboard(&exporter);
             exporter.reject();
             DisplacementImportDialog import(QStringLiteral("grid"), 3, 2, m_folder.path(), m_window);
             import.show();
             const QString imports = checkDialogKeyboard(&import);
             import.reject();
             for (const QString& found : {more, imports}) {
                 if (!found.isEmpty()) {
                     problems += (problems.isEmpty() ? QString() : QStringLiteral("; ")) + found;
                 }
             }
             return problems;
         }});
    // A target without UVs: Extract is off and the dialog says how to get UVs (QA 2026-10).
    m_steps.push_back(
        {QStringLiteral("extract needs UVs"), [] {},
         [this]() -> QString {
             ExtractMapsDialog extract({{QStringLiteral("grid"), 3, 2, false}}, 0, m_folder.path(), m_window);
             const auto* button = extract.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
             const QString why = extract.findChild<QLabel*>(QStringLiteral("extract.problem"))->text();
             if (button->isEnabled() || !why.contains(QStringLiteral("Auto UV"))) {
                 return QStringLiteral("without UVs, Extract is %1 and the dialog says \"%2\"")
                     .arg(button->isEnabled() ? QStringLiteral("on") : QStringLiteral("off"), why);
             }
             return {};
         }});
    m_steps.push_back({QStringLiteral("new project"),
                       [=, this] {
                           QString error;
                           if (!project->replaceWithEmpty(&error)) {
                               m_lastMessage = error;
                           }
                       },
                       [=, this]() -> QString {
                           const Scene* scene = m_window->viewport()->scene();
                           if (scene == nullptr || !scene->objects.empty() ||
                               !project->currentPath().isEmpty() || project->isModified()) {
                               return QStringLiteral("not an empty, untitled, unmodified project");
                           }
                           return {};
                       }});
}

void ProjectSmokeTest::addImportSteps() {
    constexpr std::size_t kLevel = 2;
    const QString layerName = QStringLiteral("Imported detail");
    const auto positions = [this] {
        const Scene* scene = m_window->viewport()->scene();
        return scene != nullptr && !scene->objects.empty() && scene->objects[0].mesh.levelCount() > kLevel
                   ? scene->objects[0].mesh.level(kLevel).positions
                   : std::vector<Vec3>{};
    };
    m_steps.push_back({QStringLiteral("the import dialog picks the map type"), [] {},
                       [this] { return checkDisplacementTypeGuess(m_window, m_folder.path()); }});
    // QA 2026-10: a failed import closed the dialog, the error in the status bar only.
    m_steps.push_back(
        {QStringLiteral("a failed import keeps its dialog open"),
         [this] {
             const QString garbage = m_folder.filePath(QStringLiteral("not_an_image.exr"));
             QFile file(garbage);
             if (file.open(QIODevice::WriteOnly)) {
                 file.write("not an image");
             }
             file.close();
             m_window->displacementImport()->showDialog();
             if (DisplacementImportDialog* dialog = openDisplacementDialog(m_window)) {
                 dialog->setPath(garbage);
                 dialog->accept(); // the file is there: the import job runs, and fails reading it
             }
         },
         [this]() -> QString {
             DisplacementImportDialog* dialog = openDisplacementDialog(m_window);
             if (m_imported < 0 && dialog == nullptr) {
                 return kWait; // running
             }
             const QString problem =
                 dialog == nullptr ? QStringLiteral("the dialog did not open again after the failed import")
                 : !dialog->request().path.endsWith(QStringLiteral("not_an_image.exr"))
                     ? QStringLiteral("the dialog lost the map's path")
                 : dialog->findChild<QLabel*>(QStringLiteral("importDisplacement.problem"))->text().isEmpty()
                     ? QStringLiteral("the dialog does not say why the import failed")
                     : QString();
             if (dialog != nullptr) {
                 dialog->reject();
             }
             m_imported = -1;
             return problem;
         }});
    m_steps.push_back({QStringLiteral("the frame before the import"), [] {},
                       [this] { return capture(QStringLiteral("before_import")); }});
    m_steps.push_back(
        {QStringLiteral("import the displacement map as a layer"),
         [=, this] {
             m_beforeImport = positions();
             DisplacementImportRequest request;
             request.object = 0;
             request.path = m_folder.filePath(QStringLiteral("maps/grid_displacement.1001.png"));
             request.settings.kind = bake::DisplacementKind::Scalar;
             request.settings.midpoint = 0.5f; // the extraction normalised the 16-bit map
             request.settings.scale = 0.2f;
             request.settings.level = kLevel;
             request.layerName = layerName;
             m_window->displacementImport()->run(request);
             // The scene changed since the last autosave (the extraction set the material's
             // normal map) and differs from its file: only the running job may defer it.
             m_refusedDuringImport = m_window->sceneChangeRefused();
             m_autosavedDuringImport = m_autosave->autosaveNow(&m_autosaveWhy);
         },
         [=, this]() -> QString {
             if (m_imported < 0 || m_window->levels()->busy()) {
                 return kWait;
             }
             if (m_imported == 0) {
                 return m_lastMessage;
             }
             if (m_refusedDuringImport.isEmpty() || m_autosavedDuringImport ||
                 m_autosaveWhy != m_refusedDuringImport) {
                 return QStringLiteral("an autosave asked for during the import was not deferred by it "
                                       "(refusal '%1', autosave %2: '%3')")
                     .arg(m_refusedDuringImport,
                          m_autosavedDuringImport ? QStringLiteral("taken") : QStringLiteral("not taken"),
                          m_autosaveWhy);
             }
             // Once the job has finished the same request is taken (so the import was the reason).
             QString why;
             if (!m_autosave->autosaveNow(&why)) {
                 return QStringLiteral("no autosave after the import: %1").arg(why);
             }
             m_autosave->waitForWriteForTesting();
             const LayerStack& stack = m_window->viewport()->scene()->objects[0].mesh.layers(kLevel);
             if (stack.layers.empty() || stack.layers.back().name != layerName.toStdString()) {
                 return QStringLiteral("no layer named '%1' on level 2").arg(layerName);
             }
             if (m_window->layers()->currentLayer() != stack.layers.back().id) {
                 return QStringLiteral("the imported layer is not the current one");
             }
             m_afterImport = positions();
             const bool finite = std::all_of(m_afterImport.begin(), m_afterImport.end(), [](Vec3 p) {
                 return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
             });
             if (sameBits(m_afterImport, m_beforeImport) || !finite) {
                 return QStringLiteral("level 2 did not move, or moved to invalid positions");
             }
             if (m_window->levels()->undoText().remove(QLatin1Char('&')) !=
                 QStringLiteral("Undo Import Displacement Map as Layer")) {
                 return QStringLiteral("the history's last step is '%1'").arg(m_window->levels()->undoText());
             }
             return {};
         }});
    // The share of pixels that differ between two kept frames, checked against "the picture
    // changed" (at least 0.5 %) or "the same picture" (at most 0.1 %).
    const auto compareFrames = [this](const QString& a, const QString& b, bool same) -> QString {
        const std::vector<render::Rgb8>& x = m_frames[a];
        const std::vector<render::Rgb8>& y = m_frames[b];
        std::size_t changed = 0;
        for (std::size_t i = 0; i < std::min(x.size(), y.size()); ++i) {
            const int d =
                std::max({std::abs(x[i].r - y[i].r), std::abs(x[i].g - y[i].g), std::abs(x[i].b - y[i].b)});
            changed += d > 4 ? 1 : 0;
        }
        const double fraction = x.size() == y.size() && !x.empty()
                                    ? static_cast<double>(changed) / static_cast<double>(x.size())
                                    : 1.0;
        if (same ? fraction > 0.001 : fraction < 0.005) {
            return QStringLiteral("%1 % of the frame differs between '%2' and '%3'")
                .arg(fraction * 100.0, 0, 'f', 2)
                .arg(a, b);
        }
        return {};
    };
    m_steps.push_back(
        {QStringLiteral("the frame shows the layer"), [] {},
         [=, this]() -> QString {
             if (const QString waiting = capture(QStringLiteral("imported")); !waiting.isEmpty()) {
                 return waiting;
             }
             return compareFrames(QStringLiteral("before_import"), QStringLiteral("imported"), false);
         }});
    m_steps.push_back(
        {QStringLiteral("undo the import"), [this] { m_window->levels()->undo(); },
         [=, this]() -> QString {
             if (m_window->levels()->busy()) {
                 return kWait;
             }
             if (!sameBits(positions(), m_beforeImport)) {
                 return QStringLiteral("level 2 is not back bit for bit");
             }
             const LayerStack& stack = m_window->viewport()->scene()->objects[0].mesh.layers(kLevel);
             if (!stack.layers.empty() && stack.layers.back().name == layerName.toStdString()) {
                 return QStringLiteral("the layer is still there");
             }
             if (const QString waiting = capture(QStringLiteral("undone")); !waiting.isEmpty()) {
                 return waiting;
             }
             return compareFrames(QStringLiteral("before_import"), QStringLiteral("undone"), true);
         }});
    m_steps.push_back({QStringLiteral("redo the import"), [this] { m_window->levels()->redo(); },
                       [=, this]() -> QString {
                           if (m_window->levels()->busy()) {
                               return kWait;
                           }
                           return sameBits(positions(), m_afterImport)
                                      ? QString()
                                      : QStringLiteral("level 2 is not the imported one bit for bit");
                       }});
}

QString ProjectSmokeTest::capture(const QString& name) {
    VulkanViewport* viewport = m_window->viewport();
    if (!m_captureRequested) {
        m_captureRequested = true;
        viewport->requestReadback();
        viewport->requestUpdate();
        return kWait;
    }
    if (!viewport->readbackRecorded()) {
        viewport->requestUpdate();
        return kWait;
    }
    m_captureRequested = false;
    const ReadbackImage image = viewport->takeReadback();
    if (!image.error.isEmpty()) {
        return QStringLiteral("readback: %1").arg(image.error);
    }
    m_frames[name] = image.pixels;
    if (!m_outputDirectory.isEmpty()) {
        QImage png(image.width, image.height, QImage::Format_RGB888);
        for (int y = 0; y < image.height; ++y) {
            for (int x = 0; x < image.width; ++x) {
                const render::Rgb8 c = image.at(x, y);
                png.setPixel(x, y, qRgb(c.r, c.g, c.b));
            }
        }
        png.save(QDir(m_outputDirectory).filePath(QStringLiteral("project_%1.png").arg(name)));
    }
    return {};
}

void ProjectSmokeTest::tick() {
    if (m_step >= m_steps.size()) {
        if (validationErrorCount() > 0) {
            finish(SmokeResult::ValidationErrors,
                   QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                       .arg(validationErrorCount()));
            return;
        }
        finish(SmokeResult::Pass, QStringLiteral("PASS, %1 project steps").arg(m_steps.size()));
        return;
    }
    Step& step = m_steps[m_step];
    if (!m_acted) {
        m_acted = true;
        m_ticks = 0;
        step.act();
        return;
    }
    const QString result = step.check();
    if (result == kWait) {
        if (++m_ticks > kStepTicks) {
            finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out in step '%1'").arg(step.name));
        }
        return;
    }
    if (!result.isEmpty()) {
        finish(SmokeResult::BrokenPromise, QStringLiteral("FAIL, step '%1': %2").arg(step.name, result));
        return;
    }
    ++m_step;
    m_acted = false;
}

void ProjectSmokeTest::finish(SmokeResult result, const QString& message) {
    m_timer.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cumadh::app
