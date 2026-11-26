// The paint smoke's project steps (smoke_paint.h, steps 8-14): the .cumadh round trip and
// export of what was painted in the app, through the one owner of the scene's paint,
// PaintController (PRD M4 "Paint layers survive .cumadh save/load bit-exactly", "Export
// OBJ/FBX with maps"; MUDBOX_PARITY §1, §9 "export flattened or per layer", §12;
// ADR-020 "Paint source", ADR-021).

#include "app/export_controller.h"
#include "app/main_window.h"
#include "app/paint_controller.h"
#include "app/paint_stroke_job.h"
#include "app/project_controller.h"
#include "app/qt_paths.h"
#include "app/smoke_paint.h"
#include "app/stroke_controller.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/image/udim.h"
#include "core/scene/scene.h"
#include "io/export/export_scene.h"
#include "io/image/image_io.h"
#include "paint/channel_stack.h"
#include "paint/paint_persistence.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace cumadh::app {
namespace {

const QString kWait = QStringLiteral("wait");

bool sameTile(const paint::Tile& a, const paint::Tile& b) {
    if (a.floatSamples() != nullptr) { // by bits: == on floats would let -0.0 equal 0.0
        const std::vector<float>& x = *a.floatSamples();
        const std::vector<float>* y = b.floatSamples();
        return y != nullptr && x.size() == y->size() &&
               std::memcmp(x.data(), y->data(), x.size() * sizeof(float)) == 0;
    }
    return a == b;
}

// The same allocated tiles, each with the same bits.
QString compareTexels(const paint::TiledTexture& a, const paint::TiledTexture& b, const QString& what) {
    const std::vector<paint::TileKey> keys = a.keys();
    if (keys != b.keys()) {
        return QStringLiteral("%1: %2 tiles saved, %3 opened")
            .arg(what)
            .arg(keys.size())
            .arg(b.keys().size());
    }
    for (const paint::TileKey key : keys) {
        if (!sameTile(*a.find(key), *b.find(key))) {
            return QStringLiteral("%1: tile %2 of UDIM %3 differs").arg(what).arg(key.index).arg(key.udim);
        }
    }
    return {};
}

// Empty if `opened` is `saved` bit for bit: channels, sizes, formats, layer ids, names,
// properties and order, every texel and every composite tile.
QString comparePaint(const paint::PaintDocument& saved, const paint::PaintDocument& opened) {
    if (saved.channels().size() != opened.channels().size()) {
        return QStringLiteral("%1 channels saved, %2 opened")
            .arg(saved.channels().size())
            .arg(opened.channels().size());
    }
    for (const auto& [channel, a] : saved.channels()) {
        const std::string_view id = paint::paintChannelId(channel);
        const QString name = QString::fromUtf8(id.data(), static_cast<qsizetype>(id.size()));
        const paint::ChannelStack* b = opened.channel(channel);
        if (b == nullptr) {
            return QStringLiteral("the %1 channel did not come back").arg(name);
        }
        if (a.side() != b->side() || !(a.format() == b->format()) || a.nextLayerId() != b->nextLayerId() ||
            a.layers().size() != b->layers().size()) {
            return QStringLiteral("the %1 channel's size, format or layer stack differs").arg(name);
        }
        for (std::size_t i = 0; i < a.layers().size(); ++i) {
            const paint::PaintLayer& x = a.layers()[i];
            const paint::PaintLayer& y = b->layers()[i];
            if (x.id != y.id || x.name != y.name || std::memcmp(&x.opacity, &y.opacity, sizeof(float)) != 0 ||
                x.visible != y.visible || x.locked != y.locked || x.blend != y.blend) {
                return QStringLiteral("layer %1 of %2: its id, name or properties differ").arg(i).arg(name);
            }
            if (const QString diff =
                    compareTexels(x.texels, y.texels, QStringLiteral("layer %1 of %2").arg(i).arg(name));
                !diff.isEmpty()) {
                return diff;
            }
        }
        if (const QString diff =
                compareTexels(a.composite(), b->composite(), name + QStringLiteral(" composite"));
            !diff.isEmpty()) {
            return diff;
        }
    }
    return {};
}

} // namespace

QString PaintSmokeTest::workerDrained() {
    if (!m_project.drained) {
        auto flag = std::make_shared<std::atomic<bool>>(false);
        m_project.drained = flag;
        m_window->strokes()->runOnWorker([flag] { flag->store(true); });
        return kWait;
    }
    if (!m_project.drained->load()) {
        return kWait;
    }
    m_project.drained.reset();
    return {};
}

void PaintSmokeTest::buildProjectSteps() {
    ProjectController* project = m_window->project();
    ExportController* exporter = m_window->exporter();
    PaintController* paint = m_window->paint();
    connect(project, &ProjectController::saved, this, [this](bool ok, const QString& text) {
        m_project.savedFile = ok ? 1 : 0;
        m_project.message = text;
    });
    connect(project, &ProjectController::opened, this, [this](bool ok, const QString& text) {
        m_project.opened = ok ? 1 : 0;
        m_project.message = text;
    });
    connect(exporter, &ExportController::finished, this, [this](bool ok, const QString& text) {
        m_project.exported = ok ? 1 : 0;
        m_project.message = text;
    });
    const QString path = m_project.folder.filePath(QStringLiteral("painted.cumadh"));
    const QString objPath = m_project.folder.filePath(QStringLiteral("painted.obj"));
    const QString fbxPath = m_project.folder.filePath(QStringLiteral("painted.fbx"));
    const auto resetReports = [this] {
        m_project.savedFile = m_project.opened = m_project.exported = -1;
        m_project.message.clear();
    };

    // 8. The B2 rule for paint: a held paint stroke refuses Save, Open, New and Export.
    m_steps.push_back({QStringLiteral("refused-mid-stroke"),
                       [=, this] {
                           resetReports();
                           m_project.refusals.clear();
                           // Down the plane across the red stroke, on the Multiply layer: a visible change.
                           stroke(pixelOf(0.3f, 0.4f), pixelOf(0.3f, 0.65f), false);
                           if (!m_window->strokes()->strokeInProgress()) {
                               m_project.refusals
                                   << QStringLiteral("the held paint stroke is not in progress");
                           }
                           // A refusal is reported at once; a command that was not refused would only
                           // report from its worker later.
                           project->saveTo(path);
                           if (m_project.savedFile != 0) {
                               m_project.refusals << QStringLiteral("Save was not refused");
                           }
                           project->open(path);
                           if (m_project.opened != 0) {
                               m_project.refusals << QStringLiteral("Open was not refused");
                           }
                           QString error;
                           if (project->replaceWithEmpty(&error)) {
                               m_project.refusals << QStringLiteral("New was not refused");
                           }
                           io::ExportOptions options;
                           options.path = toPath(objPath);
                           exporter->run(options);
                           if (m_project.exported != 0) {
                               m_project.refusals << QStringLiteral("Export was not refused");
                           }
                           releaseAt(pixelOf(0.3f, 0.65f));
                       },
                       [=, this]() -> QString {
                           if (!m_project.refusals.isEmpty()) {
                               return m_project.refusals.join(QStringLiteral("; "));
                           }
                           if (QFileInfo::exists(path) || QFileInfo::exists(objPath)) {
                               return QStringLiteral("a refused command wrote a file");
                           }
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           resetReports();
                           return {};
                       },
                       Picture::Changes, QStringLiteral("before-save")});

    // 9. Save writes PaintController's live document.
    m_steps.push_back({QStringLiteral("save"),
                       [=, this] {
                           m_project.saved = paint->paintObject(0); // kept to compare after New
                           project->saveTo(path);
                       },
                       [=, this]() -> QString {
                           if (m_project.savedFile < 0) {
                               return kWait;
                           }
                           if (m_project.savedFile == 0) {
                               return m_project.message;
                           }
                           if (!m_project.saved || m_project.saved->document.channels().empty()) {
                               return QStringLiteral("there was no paint to save");
                           }
                           if (!QFileInfo::exists(path) || project->isModified()) {
                               return QStringLiteral("no file, or still modified after saving");
                           }
                           return idle();
                       },
                       Picture::Same, QString(), QStringLiteral("before-save")});

    // 10. New Project: no scene, no paint.
    m_steps.push_back({QStringLiteral("new"),
                       [=, this] {
                           resetReports();
                           QString error;
                           if (!project->replaceWithEmpty(&error)) {
                               m_project.message = error;
                           }
                       },
                       [=, this]() -> QString {
                           if (!m_project.message.isEmpty()) {
                               return m_project.message;
                           }
                           const Scene* scene = m_window->viewport()->scene();
                           if (scene == nullptr || !scene->objects.empty() ||
                               !project->currentPath().isEmpty()) {
                               return QStringLiteral("New did not leave an empty, untitled scene");
                           }
                           if (!paint->sceneDocuments().documents.empty() ||
                               paint->paintObject(0) != nullptr || paint->stack() != nullptr) {
                               return QStringLiteral("paint is left after New");
                           }
                           return idle();
                       },
                       Picture::Changes});

    // 11. A fresh plane carries none of the old paint.
    m_steps.push_back(
        {QStringLiteral("fresh-plane"),
         [=, this] {
             resetReports();
             if (!load()) {
                 m_project.message = m_log.join(QStringLiteral(", "));
             }
         },
         [=, this]() -> QString {
             if (!m_project.message.isEmpty()) {
                 return m_project.message;
             }
             if (paint->paintObject(0) != nullptr || paint->document(0) != nullptr) {
                 return QStringLiteral("a new object has paint");
             }
             return idle();
         },
         Picture::Changes, QString(), QString(),
         [this](const ReadbackImage& image) -> QString {
             // Where the strokes were (red, green, their crossing, the held one)
             // the plane shows its unpainted material grey. (Not step 1's frame:
             // the Material panel has narrowed the viewport since.)
             for (const auto& [x, y] : {std::pair{0.35f, 0.52f}, std::pair{0.5f, 0.52f},
                                        std::pair{0.5f, 0.4f}, std::pair{0.3f, 0.6f}}) {
                 const QPointF at = pixelOf(x, y);
                 const render::Rgb8 c =
                     image.at(static_cast<int>(at.x() * image.width / m_window->viewport()->width()),
                              static_cast<int>(at.y() * image.height / m_window->viewport()->height()));
                 if (std::abs(c.r - c.g) > 25 || std::abs(c.r - c.b) > 25 || c.r < 100) {
                     return QStringLiteral("paint shows on the fresh plane at (%1, %2): (%3, %4, %5)")
                         .arg(x)
                         .arg(y)
                         .arg(c.r)
                         .arg(c.g)
                         .arg(c.b);
                 }
             }
             return {};
         }});

    // 12. Open: PaintController adopts the file's paint; the display shows it.
    m_steps.push_back({QStringLiteral("open"),
                       [=] {
                           resetReports();
                           project->open(path);
                       },
                       [=, this]() -> QString {
                           if (m_project.opened < 0) {
                               return kWait;
                           }
                           if (m_project.opened == 0) {
                               return m_project.message;
                           }
                           if (const QString busy = workerDrained(); !busy.isEmpty()) {
                               return busy; // the adopted document's composites are on their way to the GPU
                           }
                           if (const QString busy = idle(); !busy.isEmpty()) {
                               return busy;
                           }
                           const paint::PaintDocument* opened = paint->document(0);
                           if (opened == nullptr) {
                               return QStringLiteral("the opened project has no paint in PaintController");
                           }
                           const paint::ChannelStack* diffuse = opened->channel(paint::PaintChannel::Diffuse);
                           if (diffuse == nullptr || diffuse->layers().size() != 2 ||
                               diffuse->layers().back().blend != paint::BlendMode::Multiply ||
                               diffuse->layers().front().texels.keys().empty()) {
                               return QStringLiteral("the Diffuse layer stack did not come back");
                           }
                           if (const QString diff = comparePaint(m_project.saved->document, *opened);
                               !diff.isEmpty()) {
                               return diff;
                           }
                           if (project->isModified()) {
                               return QStringLiteral("modified right after opening");
                           }
                           return {};
                       },
                       Picture::Changes, QString(), QStringLiteral("before-save"),
                       [this](const ReadbackImage&) { return checkPaintedBlocks(); }});

    // 13. Export OBJ: the MTL's diffuse map is the live composite, bit for bit.
    m_steps.push_back(
        {QStringLiteral("export-obj"),
         [=] {
             resetReports();
             io::ExportOptions options;
             options.path = toPath(objPath);
             exporter->run(options);
         },
         [=, this]() -> QString {
             if (m_project.exported < 0) {
                 return kWait;
             }
             if (m_project.exported == 0) {
                 return m_project.message;
             }
             QFile mtl(m_project.folder.filePath(QStringLiteral("painted.mtl")));
             if (!mtl.open(QIODevice::ReadOnly | QIODevice::Text)) {
                 return QStringLiteral("no MTL was written");
             }
             QString reference;
             for (const QString& line : QString::fromUtf8(mtl.readAll()).split(QLatin1Char('\n'))) {
                 if (line.startsWith(QStringLiteral("map_Kd "))) {
                     reference = line.mid(7).trimmed();
                 }
             }
             if (reference.isEmpty() || !reference.endsWith(QStringLiteral(".1001.png"))) {
                 return QStringLiteral("the MTL names no painted diffuse map (map_Kd '%1')").arg(reference);
             }
             io::ImageReadResult read =
                 io::readImage(toPath(QDir(m_project.folder.path()).filePath(reference)));
             if (!read.ok()) {
                 return QStringLiteral("the diffuse map does not read: %1")
                     .arg(QString::fromStdString(read.error));
             }
             const paint::ChannelStack* diffuse = paint->document(0)->channel(paint::PaintChannel::Diffuse);
             paint::TiledTexture exported(diffuse->format(), diffuse->side());
             std::vector<paint::UdimImage> images;
             images.push_back({kFirstUdim, std::move(read.image)});
             std::string error;
             if (!paint::layerFromImages(exported, images, error)) {
                 return QStringLiteral("the diffuse map is not the channel's size or format: %1")
                     .arg(QString::fromStdString(error));
             }
             if (!sameContent(exported, diffuse->composite())) {
                 return QStringLiteral("the exported diffuse map is not the composite");
             }
             m_project.diffuseFile = QFileInfo(reference).fileName();
             return {};
         },
         Picture::Same, QString(), QStringLiteral("before-save")});

    // 14. Export FBX: the material's texture is the composite written beside it.
    m_steps.push_back({QStringLiteral("export-fbx"),
                       [=] {
                           resetReports();
                           io::ExportOptions options;
                           options.path = toPath(fbxPath);
                           exporter->run(options);
                       },
                       [=, this]() -> QString {
                           if (m_project.exported < 0) {
                               return kWait;
                           }
                           if (m_project.exported == 0) {
                               return m_project.message;
                           }
                           QFile fbx(fbxPath);
                           if (!fbx.open(QIODevice::ReadOnly) ||
                               !fbx.readAll().contains(m_project.diffuseFile.toUtf8())) {
                               return QStringLiteral("the FBX does not name %1").arg(m_project.diffuseFile);
                           }
                           if (!QFileInfo::exists(m_project.folder.filePath(m_project.diffuseFile))) {
                               return QStringLiteral("%1 is not beside the FBX").arg(m_project.diffuseFile);
                           }
                           return {};
                       },
                       Picture::Same, QString(), QStringLiteral("before-save")});
}

} // namespace cumadh::app
