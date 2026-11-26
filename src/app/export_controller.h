#pragma once

// File > Export… (MUDBOX_PARITY §12 "Export: OBJ (per level), FBX (with materials + map
// references), ... layer stack flattened/per layer, maps per §6", §9 "export flattened or
// per layer"; PRD M4 "Export OBJ/FBX with maps; export layer stack flattened or per
// layer"; io/export/export_scene.h has what is written).
//
// The dialog asks for the file (OBJ or FBX, chosen by a Format list that keeps the
// extension in step), the level (each model's shown level, or a level number), sculpt
// layers (flattened, or also one mesh file per layer), paint layers (flattened, or also
// each layer), whether to copy the material's textures beside the file, whether to
// leave hidden models out, and whether to write a decimated copy (PRD M5 "Decimation
// (quadric) for export": a share of the triangles, borders and UV seams kept). The export runs on a worker
// with progress (background_job.h), waits for strokes (sculpt or paint) and level jobs (the M2 B2 rule) and
// holds the mesh lock while it reads the meshes and the paint. The paint is PaintController's live documents
// (the one owner, ADR-020 "Paint source"): each painted channel is written as its composite (and each layer
// when asked) and referenced from the MTL or FBX material.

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

namespace cumadh::io {
struct ExportOptions;
}

namespace cumadh::app {

class BackgroundJob;
class MaterialController;
class PaintController;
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
    QString m_confirmed; // the path Browse returned: its dialog already asked about replacing
    QComboBox* m_format = nullptr;
    QComboBox* m_levelMode = nullptr;
    QSpinBox* m_level = nullptr;
    QComboBox* m_sculptLayers = nullptr;
    QComboBox* m_paintLayers = nullptr;
    QCheckBox* m_copyTextures = nullptr;
    QCheckBox* m_visibleOnly = nullptr;
    QCheckBox* m_decimate = nullptr;
    QSpinBox* m_decimatePercent = nullptr;
    QLabel* m_problem = nullptr;
};

class ExportController final : public QObject {
    Q_OBJECT

  public:
    ExportController(QWidget* window, VulkanViewport* viewport, MaterialController* materials,
                     std::function<QString()> refusal);

    void showDialog();
    void run(const io::ExportOptions& options);
    // The owner of the scene's paint, which is exported (null: no paint is written).
    void setPaint(PaintController* paint) { m_paint = paint; }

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
    PaintController* m_paint = nullptr;
    QPointer<BackgroundJob> m_job;
};

} // namespace cumadh::app
