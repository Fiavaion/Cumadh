#include "app/lighting_controller.h"

#include "app/alpha_shelf.h"
#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/json/json.h"
#include "io/image/image_io.h"
#include "platform/crash_handler.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <spdlog/spdlog.h>

namespace cumadh::app {
namespace {

// Wider sources are halved down to this before prefiltering: the mirror level is 512
// wide (render/ibl.h), so more would only cost time.
constexpr int kMostSourceWidth = 2048;

} // namespace

LightingController::LightingController(VulkanViewport* viewport, QObject* parent)
    : QObject(parent), m_viewport(viewport) {
    apply();
    request({QString(), nullptr, QString()}); // the default studio
}

LightingController::~LightingController() {
    if (m_worker.joinable()) {
        m_worker.join();
    }
}

QString LightingController::defaultEnvironmentPath() {
    return QDir(defaultAssetsDirectory()).filePath(QStringLiteral("environments/studio.exr"));
}

void LightingController::apply() {
    render::DisplayOptions options = m_viewport->displayOptions();
    options.shading = m_shading;
    options.lights = m_rig;
    m_viewport->setDisplayOptions(options);
}

void LightingController::setRig(const LightRig& rig) {
    const bool newEnvironment = rig.environment != m_rig.environment;
    m_rig = rig;
    apply();
    emit changed();
    if (newEnvironment) {
        request({QString::fromStdString(rig.environment), nullptr, QString()});
    }
}

void LightingController::setShading(render::ShadingMode mode) {
    if (mode == m_shading) {
        return;
    }
    m_shading = mode;
    apply();
    emit changed();
}

void LightingController::setEnvironmentFile(const QString& path) {
    LightRig rig = m_rig;
    rig.environment = path.toStdString();
    if (rig.environment == m_rig.environment) {
        request({path, nullptr, QString()}); // the same file again: read it again
        return;
    }
    setRig(rig);
}

void LightingController::setEnvironmentImage(std::shared_ptr<const render::EquirectImage> image,
                                             const QString& label) {
    request({QString(), std::move(image), label});
}

bool LightingController::environmentBusy() const { return m_busy || m_pending.has_value(); }

void LightingController::request(Request request) {
    if (m_busy) {
        m_pending = std::move(request); // only the latest waits
        return;
    }
    startWorker(std::move(request));
}

void LightingController::startWorker(Request request) {
    if (m_worker.joinable()) {
        m_worker.join(); // finished: it reported before m_busy was cleared
    }
    m_busy = true;
    const QString path = request.path.isEmpty() && !request.image ? defaultEnvironmentPath() : request.path;
    const QString name = request.image            ? request.label
                         : request.path.isEmpty() ? tr("Default studio")
                                                  : QFileInfo(request.path).fileName();
    m_worker = std::thread([this, path, name, image = std::move(request.image)] {
        platform::prepareThreadForCrashes(); // a stack overflow here still gets a crash file (TD-045)
        QElapsedTimer timer;
        timer.start();
        std::shared_ptr<const render::EnvironmentMaps> maps;
        QString error;
        try {
            std::shared_ptr<const render::EquirectImage> source = image;
            if (!source) {
                const io::ImageReadResult read = io::readImage(toPath(path));
                std::string why = read.error;
                if (read.ok()) {
                    source = render::equirectFromImage(read.image, kMostSourceWidth, why);
                }
                if (!source) {
                    error = tr("The environment %1 could not be used: %2")
                                .arg(QFileInfo(path).fileName(), QString::fromStdString(why));
                }
            }
            if (source) {
                maps = render::prepareEnvironment(*source);
                spdlog::info("Environment {}: {} x {} source prefiltered in {:.2f} s", name.toStdString(),
                             source->width, source->height, static_cast<double>(timer.elapsed()) / 1000.0);
            }
        } catch (const std::bad_alloc&) {
            error = tr("There is not enough memory to prepare the environment %1.").arg(name);
        } catch (const std::exception& e) { // never out of the thread's function (M4 review B1)
            //: %1 environment name, %2 the error's own (English) description
            error = tr("The environment %1 could not be prepared: %2").arg(name, QString::fromUtf8(e.what()));
        }
        QMetaObject::invokeMethod(
            this, [this, maps, name, error] { finished(maps, name, error); }, Qt::QueuedConnection);
    });
}

void LightingController::finished(std::shared_ptr<const render::EnvironmentMaps> maps, const QString& name,
                                  const QString& error) {
    m_busy = false;
    if (maps) {
        m_viewport->setEnvironment(std::move(maps));
        m_environmentName = name;
    } else {
        spdlog::warn("{}", error.toStdString());
        emit message(error);
    }
    if (m_pending) {
        Request next = std::move(*m_pending);
        m_pending.reset();
        startWorker(std::move(next));
    }
    emit environmentChanged();
}

bool LightingController::saveRig(const QString& path, QString* error) const {
    // QSaveFile: the old file stays until the new one is whole on disk (audit 2026-11-25 M5).
    QSaveFile file(path);
    const std::string text = json::write(lightRigToJson(m_rig));
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size()) ||
        !file.commit()) {
        if (error != nullptr) {
            *error = tr("%1 could not be written.").arg(QFileInfo(path).fileName());
        }
        return false;
    }
    return true;
}

bool LightingController::loadRig(const QString& path, QString* error) {
    std::string text;
    std::string why;
    std::optional<LightRig> rig;
    if (json::readSettingsFile(toPath(path), text, why)) {
        if (const std::optional<json::Value> document = json::parse(text, why)) {
            rig = lightRigFromJson(*document, why);
        }
    }
    if (!rig) {
        if (error != nullptr) {
            *error = tr("%1 is not a light rig Cumadh can read: %2")
                         .arg(QFileInfo(path).fileName(), QString::fromStdString(why));
        }
        return false;
    }
    // A relative environment path is relative to the rig file.
    if (!rig->environment.empty() && QFileInfo(QString::fromStdString(rig->environment)).isRelative()) {
        rig->environment =
            QFileInfo(path).dir().absoluteFilePath(QString::fromStdString(rig->environment)).toStdString();
    }
    setRig(*rig);
    return true;
}

} // namespace cumadh::app
