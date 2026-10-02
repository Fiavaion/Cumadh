#pragma once

// File > Export… (MUDBOX_PARITY §12 "Export: OBJ (per level), FBX (with materials + map
// references), ... layer stack flattened/per layer, maps per §6", §9 "export flattened or
// per layer"; PRD M4 "Export OBJ/FBX with maps; export layer stack flattened or per
// layer"; io/export/export_scene.h has what is written).
//
// The dialog asks for the file (OBJ or FBX, chosen by a Format list that keeps the
// extension in step), the level (each model's shown level, or a level number), sculpt
// layers (flattened, or also one mesh file per layer), paint layers (flattened, or also
// each layer), whether to copy the material's textures beside the file, and whether to
// leave hidden models out. The export runs on a worker with progress (background_job.h),
// waits for strokes and level jobs (the M2 B2 rule) and holds the mesh lock while it reads
// the meshes.

#include "paint/channel_stack.h"

#include <QDialog>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QWidget;

namespace cre::io {
struct ExportOptions;
}

namespace cre::app {

class BackgroundJob;
class MaterialController;
class VulkanViewport;

class ExportDialog final : public QDialog {
    Q_OBJECT

  public:
    ExportDialog(const QString& path, int highestLevel, QWidget* parent);
    io::ExportOptions options() const;
    void accept() override;

  private:
    void browse();
    void formatChanged();

    QLineEdit* m_path = nullptr;
    QComboBox* m_format = nullptr;
    QComboBox* m_levelMode = nullptr;
    QSpinBox* m_level = nullptr;
    QComboBox* m_sculptLayers = nullptr;
    QComboBox* m_paintLayers = nullptr;
    QCheckBox* m_copyTextures = nullptr;
    QCheckBox* m_visibleOnly = nullptr;
    QLabel* m_problem = nullptr;
};

class ExportController final : public QObject {
    Q_OBJECT

  public:
    ExportController(QWidget* window, VulkanViewport* viewport, MaterialController* materials,
                     std::function<QString()> refusal);

    void showDialog();
    void run(const io::ExportOptions& options);
    // Where each object's paint comes from (null: none).
    void setPaintSource(std::function<std::vector<const paint::PaintDocument*>()> source) {
        m_paintSource = std::move(source);
    }

    bool busy() const { return m_job != nullptr; }
    void shutDown();

  signals:
    void message(const QString& text);
    void finished(bool ok, const QString& message, const QStringList& files);

  private:
    QWidget* m_window;
    VulkanViewport* m_viewport;
    MaterialController* m_materials;
    std::function<QString()> m_refusal;
    std::function<std::vector<const paint::PaintDocument*>()> m_paintSource;
    QPointer<BackgroundJob> m_job;
};

} // namespace cre::app
