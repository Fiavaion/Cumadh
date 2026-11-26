#include "app/recovery_checks.h"

#include "app/qt_paths.h"
#include "app/recovery.h"
#include "core/mesh/primitives.h"
#include "core/scene/scene.h"
#include "core/undo/layer_commands.h"
#include "io/project/project.h"
#include "io/project/project_snapshot.h"
#include "platform/crash_handler.h"

#include <QFileInfo>

#include <cstdio>
#include <random>
#include <vector>

namespace cumadh::app {

namespace {

void moveVertices(MultiresMesh& mesh, std::size_t level, uint32_t layer, uint32_t seed, uint32_t every) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> offset(-0.01f, 0.01f);
    const Mesh& m = mesh.level(level);
    std::vector<uint32_t> vertices;
    std::vector<Vec3> positions;
    for (uint32_t v = 0; v < m.vertexCount(); v += every) {
        vertices.push_back(v);
        positions.push_back(m.positions[v] + Vec3{offset(random), offset(random), offset(random)});
    }
    mesh.setPositions(level, vertices, positions, layer);
}

template <typename T>
void append(QByteArray& bytes, const std::vector<T>& values) {
    bytes.append(reinterpret_cast<const char*>(values.data()),
                 static_cast<qsizetype>(values.size() * sizeof(T)));
}

int fail(const QString& why) {
    std::fprintf(stderr, "FAIL, %s\n", why.toUtf8().constData());
    return 1;
}

} // namespace

Scene makeRecoveryTestScene() {
    MultiresMesh mesh(makeQuadSphere(3));
    moveVertices(mesh, 0, kBaseDetail, 1, 1);
    for (int i = 0; i < 2; ++i) {
        mesh.addLevel();
        moveVertices(mesh, mesh.activeLevel(), kBaseDetail, 10 + static_cast<uint32_t>(i), 3);
    }
    AddLayerCommand layer(mesh, 2, "Wrinkles");
    layer.redo();
    moveVertices(mesh, 2, layer.id(), 21, 2);
    const std::vector<uint32_t> frozen = {0, 4, 8, 12};
    const std::vector<float> values = {1.0f, 0.5f, 0.25f, 1.0f};
    mesh.setFreeze(2, frozen, values);
    Scene scene;
    scene.objects.push_back(SceneObject{"sphere", std::move(mesh), true});
    return scene;
}

QByteArray sceneBytes(const Scene& scene) {
    QByteArray bytes;
    for (const SceneObject& object : scene.objects) {
        bytes.append(object.name.c_str());
        const MultiresMesh& mesh = object.mesh;
        for (std::size_t k = 0; k < mesh.levelCount(); ++k) {
            const MultiresLevel& level = mesh.levelData(k);
            append(bytes, level.mesh->positions);
            append(bytes, level.mesh->freeze);
            append(bytes, level.detail);
            for (const SculptLayer& layer : level.layers.layers) {
                bytes.append(layer.name.c_str());
                for (uint32_t v = 0; v < layer.offsets.vertexCount(); ++v) {
                    const Vec3 offset = layer.offsets.at(v);
                    bytes.append(reinterpret_cast<const char*>(&offset), sizeof(Vec3));
                }
            }
        }
    }
    return bytes;
}

int runCrashTest(RecoverySession& session, const QString& kind) {
    platform::TestCrash crash = platform::TestCrash::InvalidAccess;
    if (kind == QLatin1String("abort")) {
        crash = platform::TestCrash::Abort;
    } else if (kind == QLatin1String("invalid-parameter")) {
        crash = platform::TestCrash::InvalidParameter;
    } else if (kind == QLatin1String("worker-overflow")) {
        crash = platform::TestCrash::WorkerStackOverflow;
    } else if (kind != QLatin1String("access")) {
        std::fprintf(stderr,
                     "cumadh: --crash-kind %s is not access, abort, invalid-parameter or worker-overflow\n",
                     kind.toUtf8().constData());
        return 2;
    }
    if (!session.active()) {
        return fail(QStringLiteral("the session marker could not be taken"));
    }
    const Scene scene = makeRecoveryTestScene();
    const io::ProjectSave save{&scene, {}, {}};
    // As AutosaveController does it: copy, then write the copy into the scene's folder.
    const std::unique_ptr<io::ProjectSnapshot> snapshot = io::snapshotProject(save);
    const QString folder = session.sceneFolder(sceneKey(QString()));
    if (!writeSceneInfo(folder, QStringLiteral("sphere"), QString())) {
        return fail(QStringLiteral("scene.json could not be written"));
    }
    const QString path = nextAutosavePath(folder);
    const io::ProjectSaveResult written = io::writeProjectSnapshot(toPath(path), *snapshot);
    if (!written.ok()) {
        return fail(QStringLiteral("the autosave could not be written: %1")
                        .arg(QString::fromStdString(written.error)));
    }
    std::fprintf(stderr, "Autosaved %s; crashing on purpose\n", path.toUtf8().constData());
    std::fflush(stderr);
    platform::crashForTest(crash);
}

int runRecoverTest(RecoverySession& session) {
    if (!session.active()) {
        return fail(QStringLiteral("the session marker could not be taken"));
    }
    const std::vector<RecoveryCandidate> candidates = session.findOrphans();
    if (candidates.size() != 1) {
        return fail(QStringLiteral("%1 recovery candidates where the crashed session left one")
                        .arg(candidates.size()));
    }
    const RecoveryCandidate& candidate = candidates.front();
    if (candidate.name != QStringLiteral("sphere") || !candidate.source.isEmpty()) {
        return fail(
            QStringLiteral("the candidate is \"%1\" from \"%2\"").arg(candidate.name, candidate.source));
    }
    // As ProjectController::openRecovered: the newest copy that reads (review F1).
    io::ProjectReadResult read;
    QString recovered;
    for (const QString& file : candidate.files) {
        read = io::loadProject(toPath(file));
        if (read.ok()) {
            recovered = file;
            break;
        }
        std::fprintf(stderr, "%s does not open (%s); trying an older copy\n", file.toUtf8().constData(),
                     read.error.c_str());
    }
    if (!read.ok()) {
        return fail(QStringLiteral("no autosave opens: %1").arg(QString::fromStdString(read.error)));
    }
    if (sceneBytes(read.project->scene) != sceneBytes(makeRecoveryTestScene())) {
        return fail(QStringLiteral("the recovered scene differs from the one autosaved"));
    }
    session.adopt(candidate);
    session.endCleanly();
    if (QFileInfo::exists(candidate.folder)) {
        return fail(QStringLiteral("the recovered copy was not removed at the clean end"));
    }
    std::fprintf(stdout, "PASS, recovered %s bit for bit\n", recovered.toUtf8().constData());
    return 0;
}

} // namespace cumadh::app
