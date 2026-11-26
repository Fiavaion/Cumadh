// The project smoke's steps that import the extracted displacement map as a sculpt layer.
#include "app/smoke_project.h"

#include "app/autosave_controller.h"
#include "app/background_job.h"
#include "app/displacement_import_controller.h"
#include "app/displacement_import_dialog.h"
#include "app/layer_controller.h"
#include "app/level_controller.h"
#include "app/main_window.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "app/smoke_project_checks.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/scene/scene.h"
#include "core/undo/layer_commands.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace cumadh::app {

namespace {

const QString kWait = QStringLiteral("wait");

template <typename T>
bool sameBits(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

} // namespace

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

} // namespace cumadh::app
