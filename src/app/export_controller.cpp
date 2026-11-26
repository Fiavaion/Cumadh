#include "app/export_controller.h"

#include "app/background_job.h"
#include "app/material_controller.h"
#include "app/paint_controller.h"
#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/widget_keys.h"
#include "core/scene/scene.h"
#include "io/export/export_scene.h"

#include "app/app_settings.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <memory>
#include <mutex>

namespace cumadh::app {

namespace {

const QString kPathKey = QStringLiteral("export/path");

} // namespace

// ---- ExportDialog ----

ExportDialog::ExportDialog(const QString& path, int highestLevel, QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Export"));
    setObjectName(QStringLiteral("dialog.export"));
    auto* form = new QFormLayout;

    m_path = new QLineEdit(path, this);
    m_path->setObjectName(QStringLiteral("export.path"));
    auto* browse = new QPushButton(tr("Bro&wse…"), this);
    browse->setObjectName(QStringLiteral("export.browse"));
    browse->setAccessibleName(tr("Browse for the file to export"));
    auto* pathRow = new QHBoxLayout;
    pathRow->addWidget(m_path, 1);
    pathRow->addWidget(browse);
    auto* pathLabel = new QLabel(tr("&File:"), this);
    pathLabel->setBuddy(m_path);
    form->addRow(pathLabel, pathRow);

    m_format = new QComboBox(this);
    m_format->setObjectName(QStringLiteral("export.format"));
    m_format->addItems({tr("OBJ with an MTL material library (.obj)"), tr("FBX 7.4 binary (.fbx)")});
    m_format->setCurrentIndex(path.endsWith(QStringLiteral(".fbx"), Qt::CaseInsensitive) ? 1 : 0);
    form->addRow(tr("F&ormat:"), m_format);

    m_levelMode = new QComboBox(this);
    m_levelMode->setObjectName(QStringLiteral("export.levelMode"));
    m_levelMode->addItems({tr("Each model's shown level"), tr("This level:")});
    m_level = new QSpinBox(this);
    m_level->setObjectName(QStringLiteral("export.level"));
    m_level->setRange(0, std::max(0, highestLevel));
    m_level->setValue(std::max(0, highestLevel));
    m_level->setAccessibleName(tr("Level to export"));
    m_level->setEnabled(false);
    auto* levelRow = new QHBoxLayout;
    levelRow->addWidget(m_levelMode, 1);
    levelRow->addWidget(m_level);
    auto* levelLabel = new QLabel(tr("&Level:"), this);
    levelLabel->setBuddy(m_levelMode);
    form->addRow(levelLabel, levelRow);

    m_sculptLayers = new QComboBox(this);
    m_sculptLayers->setObjectName(QStringLiteral("export.sculptLayers"));
    m_sculptLayers->addItems({tr("Flattened (as shown)"), tr("Flattened, and one mesh file per layer")});
    form->addRow(tr("&Sculpt layers:"), m_sculptLayers);
    m_paintLayers = new QComboBox(this);
    m_paintLayers->setObjectName(QStringLiteral("export.paintLayers"));
    m_paintLayers->addItems({tr("Flattened per channel"), tr("Flattened, and every layer's images")});
    form->addRow(tr("&Paint layers:"), m_paintLayers);
    m_copyTextures = new QCheckBox(tr("&Copy the materials' textures beside the file"), this);
    m_copyTextures->setObjectName(QStringLiteral("export.copyTextures"));
    m_copyTextures->setChecked(true);
    form->addRow(QString(), m_copyTextures);
    m_visibleOnly = new QCheckBox(tr("Leave &hidden models out"), this);
    m_visibleOnly->setObjectName(QStringLiteral("export.visibleOnly"));
    m_visibleOnly->setChecked(true);
    form->addRow(QString(), m_visibleOnly);
    // PRD M5 "Decimation (quadric) for export" (remesh/decimate.h): a decimated copy is
    // written; the scene is not changed.
    m_decimate = new QCheckBox(tr("&Decimate to"), this);
    m_decimate->setObjectName(QStringLiteral("export.decimate"));
    m_decimate->setAccessibleDescription(
        tr("Writes a copy with fewer triangles, its borders and UV seams kept; the scene is not changed"));
    m_decimatePercent = new QSpinBox(this);
    m_decimatePercent->setObjectName(QStringLiteral("export.decimatePercent"));
    m_decimatePercent->setRange(1, 99);
    m_decimatePercent->setValue(25);
    //: After "Decimate to": the share of the triangles kept
    m_decimatePercent->setSuffix(tr(" % of the triangles"));
    m_decimatePercent->setAccessibleName(tr("Share of the triangles to keep, in percent"));
    m_decimatePercent->setEnabled(false);
    auto* decimateRow = new QHBoxLayout;
    decimateRow->addWidget(m_decimate);
    decimateRow->addWidget(m_decimatePercent, 1);
    form->addRow(QString(), decimateRow);

    m_problem = new QLabel(this);
    m_problem->setObjectName(QStringLiteral("export.problem"));
    m_problem->setWordWrap(true);
    m_problem->setAccessibleName(tr("Why the export cannot start"));
    makeKeyboardReadable(m_problem);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("&Export"));
    connect(buttons, &QDialogButtonBox::accepted, this, &ExportDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(browse, &QPushButton::clicked, this, &ExportDialog::browse);
    connect(m_format, &QComboBox::currentIndexChanged, this, &ExportDialog::formatChanged);
    connect(m_levelMode, &QComboBox::currentIndexChanged, this,
            [this](int index) { m_level->setEnabled(index == 1); });
    connect(m_decimate, &QCheckBox::toggled, m_decimatePercent, &QSpinBox::setEnabled);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_problem);
    layout->addWidget(buttons);
    m_path->setFocus();
}

void ExportDialog::formatChanged() {
    QString path = typedPath(m_path->text());
    const QString wanted = m_format->currentIndex() == 1 ? QStringLiteral(".fbx") : QStringLiteral(".obj");
    const QFileInfo info(path);
    if (!path.isEmpty() && !path.endsWith(wanted, Qt::CaseInsensitive)) {
        path = QDir(info.path()).filePath(info.completeBaseName() + wanted);
        m_path->setText(QDir::toNativeSeparators(path));
    }
}

void ExportDialog::browse() {
    const QString filter = m_format->currentIndex() == 1 ? tr("FBX (*.fbx)") : tr("OBJ (*.obj)");
    const QString path = QFileDialog::getSaveFileName(this, tr("Export"), m_path->text(), filter);
    if (!path.isEmpty()) {
        m_path->setText(QDir::toNativeSeparators(path));
        m_confirmed = m_path->text();
        formatChanged();
    }
}

io::ExportOptions ExportDialog::options() const {
    io::ExportOptions out;
    out.path = toPath(typedPath(m_path->text()));
    if (m_levelMode->currentIndex() == 1) {
        out.level = static_cast<std::size_t>(m_level->value());
    }
    out.sculptLayers =
        m_sculptLayers->currentIndex() == 1 ? io::LayerExport::PerLayer : io::LayerExport::Flattened;
    out.paintLayers =
        m_paintLayers->currentIndex() == 1 ? io::LayerExport::PerLayer : io::LayerExport::Flattened;
    out.copyTextures = m_copyTextures->isChecked();
    out.visibleOnly = m_visibleOnly->isChecked();
    if (m_decimate->isChecked()) {
        out.decimateRatio = static_cast<float>(m_decimatePercent->value()) / 100.0f;
    }
    return out;
}

void ExportDialog::accept() {
    const QString path = typedPath(m_path->text());
    if (path != m_path->text()) {
        m_path->setText(path); // a pasted "quoted path": shown as it is used
    }
    QString problem;
    if (path.isEmpty()) {
        problem = tr("Choose the file to export to.");
    } else if (!path.endsWith(QStringLiteral(".obj"), Qt::CaseInsensitive) &&
               !path.endsWith(QStringLiteral(".fbx"), Qt::CaseInsensitive)) {
        problem = tr("The file name must end in .obj or .fbx.");
    } else if (!QFileInfo(QFileInfo(path).absolutePath()).isDir()) {
        problem = tr("The folder %1 does not exist.").arg(QFileInfo(path).absolutePath());
    }
    m_problem->setText(problem);
    if (!problem.isEmpty()) {
        m_problem->setFocus();
        return;
    }
    // A typed path gets the question Browse's dialog asks (audit 2026-11-25 M6).
    if (QFileInfo::exists(path) && m_path->text() != m_confirmed &&
        QMessageBox::question(this, tr("Export"),
                              tr("%1 already exists. Replace it?").arg(QFileInfo(path).fileName()),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    QDialog::accept();
}

// ---- ExportController ----

ExportController::ExportController(QWidget* window, VulkanViewport* viewport, MaterialController* materials,
                                   std::function<QString()> refusal)
    : QObject(window), m_window(window), m_viewport(viewport), m_materials(materials),
      m_refusal(std::move(refusal)) {}

void ExportController::showDialog() {
    int highest = 0;
    if (const Scene* scene = m_viewport->scene()) {
        for (const SceneObject& object : scene->objects) {
            highest = std::max(highest, static_cast<int>(object.mesh.highestLevel()));
        }
    }
    QString path = appSettings().value(kPathKey).toString();
    if (path.isEmpty()) {
        path = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
                   .filePath(tr("export.obj"));
    }
    auto* dialog = new ExportDialog(QDir::toNativeSeparators(path), highest, m_window);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const io::ExportOptions options = dialog->options();
        appSettings().setValue(kPathKey, toQString(options.path));
        run(options);
    });
    dialog->open();
}

void ExportController::run(const io::ExportOptions& options) {
    QString refused = m_job != nullptr ? tr("An export is already running.") : m_refusal();
    const std::shared_ptr<Scene> scene = m_viewport->sharedScene();
    if (refused.isEmpty() && (scene == nullptr || scene->objects.empty())) {
        refused = tr("The scene is empty.");
    }
    if (!refused.isEmpty()) {
        const QString text = tr("Nothing was exported: %1").arg(refused);
        emit message(text);
        emit finished(false, text, {});
        return;
    }
    auto input = std::make_shared<io::ExportInput>();
    input->scene = scene.get();
    for (std::size_t i = 0; i < scene->objects.size(); ++i) {
        input->materials.emplace_back(m_materials->materialOf(i));
    }
    std::shared_ptr<const void> keep; // the paint documents, alive until the export ends
    if (m_paint != nullptr) {
        PaintController::SceneDocuments paint = m_paint->sceneDocuments();
        input->paint = std::move(paint.documents);
        keep = std::move(paint.owner);
    }
    auto result = std::make_shared<io::ExportResult>();
    const std::shared_ptr<std::timed_mutex> lock = m_viewport->sharedMeshLock();
    const QString fileName = toQString(options.path.filename());
    m_job = BackgroundJob::start(
        m_window, tr("Export"), tr("Exporting %1…").arg(fileName), false,
        [scene, keep, input, options, result, lock](JobProgress& progress) {
            const std::scoped_lock held(*lock);
            *result = io::exportScene(*input, options);
            progress.report(1.0);
        },
        [this, result, fileName](const QString& failure) {
            m_job = nullptr;
            if (!failure.isEmpty()) {
                result->files.clear();
                result->error = failure.toStdString();
            }
            QStringList files;
            for (const std::filesystem::path& file : result->files) {
                files << toQString(file);
            }
            QString text =
                result->ok()
                    ? tr("Exported %1 (%n file(s) written).", nullptr, static_cast<int>(files.size()))
                          .arg(fileName)
                    : tr("Could not export %1: %2").arg(fileName, QString::fromStdString(result->error));
            for (const std::string& note : result->notes) {
                text += QStringLiteral(" ") + QString::fromStdString(note) + QStringLiteral(".");
            }
            emit message(text);
            emit finished(result->ok(), text, files);
        });
}

void ExportController::shutDown() {
    if (m_job != nullptr) {
        m_job->cancelAndWait();
        m_job = nullptr;
    }
}

} // namespace cumadh::app
