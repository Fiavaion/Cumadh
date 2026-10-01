#include "app/golden_brushes.h"
#include "app/alpha_shelf.h"

#include "app/main_window.h"
#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/vulkan_validation.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/scene.h"
#include "io/obj.h"
#include "sculpt/stroke_fixture.h"

#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QLayout>

#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace cre::app {
namespace {

constexpr int kWarmupFrames = 5;
constexpr int kSettleFrames = 3;    // frames between showing a result and reading it back
constexpr int kTimeoutMs = 300'000; // three level-3 spheres in a debug build
constexpr int kViewportWidth = 800; // the fixtures' viewport (logical pixels)
constexpr int kViewportHeight = 600;
// A reduced pixel counts as changed by a stroke above this many levels (the reduction
// averages 4 x 4 or more frame pixels, so rendering noise stays well below it).
constexpr int kChangedLevels = 3;

QString idOf(std::size_t k) {
    return QString::fromLatin1(sculpt::brushId(static_cast<sculpt::BrushKind>(k)));
}

// The central 4:3 part of the frame, averaged down to kWidth x kHeight.
std::optional<QImage> reduce(const ReadbackImage& frame, QString& error) {
    const int height = frame.height;
    const int width = height * 4 / 3;
    if (frame.width < width || height < GoldenBrushTest::kHeight) {
        error = QStringLiteral("the viewport (%1 x %2) is narrower than 4:3 or too small")
                    .arg(frame.width)
                    .arg(height);
        return std::nullopt;
    }
    const int left = (frame.width - width) / 2;
    QImage image(GoldenBrushTest::kWidth, GoldenBrushTest::kHeight, QImage::Format_RGB888);
    for (int y = 0; y < GoldenBrushTest::kHeight; ++y) {
        const int y0 = y * height / GoldenBrushTest::kHeight;
        const int y1 = (y + 1) * height / GoldenBrushTest::kHeight;
        for (int x = 0; x < GoldenBrushTest::kWidth; ++x) {
            const int x0 = left + x * width / GoldenBrushTest::kWidth;
            const int x1 = left + (x + 1) * width / GoldenBrushTest::kWidth;
            double r = 0.0;
            double g = 0.0;
            double b = 0.0;
            for (int sy = y0; sy < y1; ++sy) {
                for (int sx = x0; sx < x1; ++sx) {
                    const render::Rgb8 p = frame.at(sx, sy);
                    r += p.r;
                    g += p.g;
                    b += p.b;
                }
            }
            const double n = static_cast<double>((y1 - y0) * (x1 - x0));
            image.setPixel(x, y,
                           qRgb(static_cast<int>(std::lround(r / n)), static_cast<int>(std::lround(g / n)),
                                static_cast<int>(std::lround(b / n))));
        }
    }
    return image;
}

struct Difference {
    double mean = 0.0;     // mean absolute difference over every channel
    double outliers = 0.0; // fraction of pixels with a channel off by more than kPixelTolerance
    double changed = 0.0;  // fraction of pixels that differ by more than kChangedLevels
};

Difference difference(const QImage& a, const QImage& b) {
    Difference d;
    const int n = a.width() * a.height();
    for (int y = 0; y < a.height(); ++y) {
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y);
            const QRgb q = b.pixel(x, y);
            const int dr = std::abs(qRed(p) - qRed(q));
            const int dg = std::abs(qGreen(p) - qGreen(q));
            const int db = std::abs(qBlue(p) - qBlue(q));
            d.mean += dr + dg + db;
            const int worst = std::max({dr, dg, db});
            d.outliers += worst > GoldenBrushTest::kPixelTolerance ? 1 : 0;
            d.changed += worst > kChangedLevels ? 1 : 0;
        }
    }
    d.mean /= 3.0 * n;
    d.outliers /= n;
    d.changed /= n;
    return d;
}

QImage toImage(const ReadbackImage& frame) {
    QImage image(frame.width, frame.height, QImage::Format_RGB888);
    for (int y = 0; y < frame.height; ++y) {
        for (int x = 0; x < frame.width; ++x) {
            const render::Rgb8 p = frame.at(x, y);
            image.setPixel(x, y, qRgb(p.r, p.g, p.b));
        }
    }
    return image;
}

} // namespace

GoldenBrushTest::GoldenBrushTest(MainWindow* window, QString goldenDir, bool write, QString outputDir)
    : m_window(window), m_goldenDir(std::move(goldenDir)), m_write(write), m_outputDir(std::move(outputDir)) {
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this,
            [this] { finish(SmokeResult::Timeout, QStringLiteral("FAIL, timed out")); });
    connect(m_window->viewport(), &VulkanViewport::framePresented, this, &GoldenBrushTest::onFramePresented);
}

void GoldenBrushTest::start() {
    m_watchdog.start(kTimeoutMs);
    if (!m_outputDir.isEmpty()) {
        QDir().mkpath(m_outputDir);
    }
    // The fixtures' viewport size, whatever the screen's scale factor. The panels are
    // hidden first: their minimum heights (17 brush buttons, curve editors) would hold
    // the window taller than the viewport needs.
    for (QDockWidget* dock : m_window->findChildren<QDockWidget*>()) {
        dock->hide();
    }
    m_window->layout()->activate(); // the central widget takes the panels' room now
    QWidget* container = m_window->centralWidget();
    m_window->resize(m_window->size() + QSize(kViewportWidth, kViewportHeight) - container->size());
    m_window->viewport()->requestUpdate();
}

void GoldenBrushTest::onFramePresented() {
    if (m_finished) {
        return;
    }
    VulkanViewport* viewport = m_window->viewport();
    if (!m_started) {
        if (!viewport->rendererRunning() || ++m_warmup < kWarmupFrames) {
            viewport->requestUpdate();
            return;
        }
        m_started = true;
        QTimer::singleShot(0, this, [this] {
            const QString error = show(-1);
            if (!error.isEmpty()) {
                finish(SmokeResult::ImportFailed, QStringLiteral("FAIL, ") + error);
            }
        });
        return;
    }
    if (m_settle > 0) {
        if (--m_settle == 0) {
            viewport->requestReadback();
            m_captureRequested = true;
        }
        viewport->requestUpdate();
        return;
    }
    if (m_captureRequested && viewport->readbackRecorded()) {
        m_captureRequested = false;
        QTimer::singleShot(0, this, &GoldenBrushTest::captured);
    }
}

QString GoldenBrushTest::show(int index) {
    // The unsculpted sphere uses the first brush's fixture for mesh, level and camera.
    const std::size_t brush = index < 0 ? 0 : static_cast<std::size_t>(index);
    const QString path = QDir(m_goldenDir).filePath(QStringLiteral("brush_%1.json").arg(idOf(brush)));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QStringLiteral("cannot read %1").arg(path);
    }
    std::string error;
    std::optional<sculpt::StrokeFixture> fixture =
        sculpt::parseStrokeFixture(file.readAll().toStdString(), error);
    // The stamps and stencils fixtures name, decoded from the default libraries the app
    // shows (MUDBOX_PARITY §5): the same pixels as the headless test's copies.
    const sculpt::AlphaResolver alphas = [this](sculpt::AlphaKind kind, const std::string& name) {
        return (kind == sculpt::AlphaKind::Stamp ? m_window->stamps() : m_window->stencils())
            ->image(QString::fromStdString(name));
    };
    if (!fixture || !sculpt::resolveFixtureAlphas(*fixture, alphas, error)) {
        return QStringLiteral("%1: %2").arg(path, QString::fromStdString(error));
    }
    const std::filesystem::path root = toPath(m_goldenDir).parent_path().parent_path();
    const io::ObjReadResult read = io::loadObjFile(root / fixture->meshPath);
    if (!read.ok()) {
        return QString::fromStdString(read.error);
    }
    auto scene = std::make_shared<Scene>();
    scene->objects.push_back(SceneObject{"sphere", MultiresMesh(read.mesh), true});
    MultiresMesh& mesh = scene->objects.front().mesh;
    for (uint32_t k = 0; k < fixture->level; ++k) {
        if (mesh.addLevel().status != AddLevelStatus::Added) {
            return QStringLiteral("level %1 could not be added").arg(k + 1);
        }
    }
    if (index >= 0 && !fixture->after.empty()) { // the stroke it comes after, first
        QFile firstFile(QDir(m_goldenDir).filePath(QString::fromStdString(fixture->after)));
        std::optional<sculpt::StrokeFixture> first;
        if (firstFile.open(QIODevice::ReadOnly)) {
            first = sculpt::parseStrokeFixture(firstFile.readAll().toStdString(), error);
        }
        if (!first || !sculpt::resolveFixtureAlphas(*first, alphas, error) ||
            sculpt::replayStroke(mesh, *first) == nullptr) {
            return QStringLiteral("%1: its first stroke could not be replayed").arg(path);
        }
    }
    if (index >= 0) {
        const std::vector<Vec3> before = mesh.active().positions;
        if (sculpt::replayStroke(mesh, *fixture) == nullptr) {
            return QStringLiteral("the %1 stroke moved nothing").arg(idOf(brush));
        }
        // The same edit the CPU golden test checks (cre_headless): here only its size.
        const std::size_t moved = sculpt::movedVertices(before, mesh.active().positions).size();
        m_log << QStringLiteral("%1: %2 vertices moved (fixture %3)")
                     .arg(idOf(brush))
                     .arg(moved)
                     .arg(fixture->moved.size());
    }
    QString uploadError;
    VulkanViewport* viewport = m_window->viewport();
    if (!viewport->setScene(scene, &uploadError)) {
        return uploadError;
    }
    render::DisplayOptions options;
    options.wireframe = false;
    options.grid = false;
    options.groundPlane = false;
    viewport->setDisplayOptions(options);
    viewport->camera() = fixture->camera;
    viewport->notifyCameraChanged();
    m_index = index;
    m_baseline = index >= 0 ? baselineOf(static_cast<std::size_t>(index)) : QStringLiteral("plain");
    m_settle = kSettleFrames;
    viewport->requestUpdate();
    return {};
}

void GoldenBrushTest::captured() {
    ReadbackImage frame = m_window->viewport()->takeReadback();
    if (!frame.error.isEmpty()) {
        finish(SmokeResult::ReadbackUnsupported, QStringLiteral("FAIL, readback: %1").arg(frame.error));
        return;
    }
    QString error;
    const std::optional<QImage> reduced = reduce(frame, error);
    if (!reduced) {
        finish(SmokeResult::WrongColour, QStringLiteral("FAIL, ") + error);
        return;
    }
    const QString name = m_index < 0 ? QStringLiteral("plain") : idOf(static_cast<std::size_t>(m_index));
    if (!m_outputDir.isEmpty()) {
        toImage(frame).save(QDir(m_outputDir).filePath(QStringLiteral("golden_%1_frame.png").arg(name)));
        reduced->save(QDir(m_outputDir).filePath(QStringLiteral("golden_%1.png").arg(name)));
    }
    m_images.insert(name, *reduced);
    if (m_index >= 0) {
        if (!m_images.contains(m_baseline)) {
            finish(
                SmokeResult::WrongColour,
                QStringLiteral("FAIL, %1 comes after %2, which was not shown first").arg(name, m_baseline));
            return;
        }
        const Difference fromPlain = difference(*reduced, m_images.value(m_baseline));
        m_log << QStringLiteral("%1: %2 % of the image changed by the stroke (from %3)")
                     .arg(name)
                     .arg(fromPlain.changed * 100.0, 0, 'f', 2)
                     .arg(m_baseline);
        if (fromPlain.changed < kVisibleFraction) {
            finish(SmokeResult::WrongColour,
                   QStringLiteral("FAIL, the %1 stroke does not show (%2 % of pixels changed)")
                       .arg(name)
                       .arg(fromPlain.changed * 100.0, 0, 'f', 3));
            return;
        }
        const QString reference = QDir(m_goldenDir).filePath(QStringLiteral("brush_%1.png").arg(name));
        if (m_write) {
            if (!reduced->save(reference)) {
                finish(SmokeResult::WrongColour, QStringLiteral("FAIL, cannot write %1").arg(reference));
                return;
            }
            m_log << QStringLiteral("wrote %1").arg(reference);
        } else {
            QImage stored(reference);
            if (stored.isNull() || stored.size() != reduced->size()) {
                finish(SmokeResult::WrongColour,
                       QStringLiteral("FAIL, no usable reference %1").arg(reference));
                return;
            }
            const Difference d = difference(*reduced, stored.convertToFormat(QImage::Format_RGB888));
            m_log << QStringLiteral("%1: mean difference %2, %3 % of pixels over %4")
                         .arg(name)
                         .arg(d.mean, 0, 'f', 3)
                         .arg(d.outliers * 100.0, 0, 'f', 3)
                         .arg(kPixelTolerance);
            if (d.mean > kMeanTolerance || d.outliers > kOutlierFraction) {
                finish(SmokeResult::WrongColour,
                       QStringLiteral(
                           "FAIL, %1 differs from its reference: mean %2 (at most %3), %4 % of pixels "
                           "over %5 (at most %6 %)")
                           .arg(name)
                           .arg(d.mean, 0, 'f', 3)
                           .arg(kMeanTolerance)
                           .arg(d.outliers * 100.0, 0, 'f', 3)
                           .arg(kPixelTolerance)
                           .arg(kOutlierFraction * 100.0));
                return;
            }
        }
    }
    if (validationErrorCount() > 0) {
        finish(SmokeResult::ValidationErrors,
               QStringLiteral("FAIL, the Vulkan validation layer reported %1 error(s)")
                   .arg(validationErrorCount()));
        return;
    }
    if (const int next = nextIndex(); next >= 0) {
        const QString showError = show(next);
        if (!showError.isEmpty()) {
            finish(SmokeResult::ImportFailed, QStringLiteral("FAIL, ") + showError);
        }
        return;
    }
    // The plain sphere and every brush but Freeze, which moves nothing (ADR-014).
    if (m_images.size() < static_cast<qsizetype>(sculpt::kBrushKindCount)) {
        finish(SmokeResult::ImportFailed,
               QStringLiteral("FAIL, some fixtures come after a fixture that is never shown"));
        return;
    }
    finish(SmokeResult::Pass, QStringLiteral("PASS, %1").arg(m_log.join(QStringLiteral("; "))));
}

QString GoldenBrushTest::baselineOf(std::size_t index) {
    const QString id = idOf(index);
    if (!m_baselines.contains(id)) {
        QString baseline = QStringLiteral("plain");
        QFile file(QDir(m_goldenDir).filePath(QStringLiteral("brush_%1.json").arg(id)));
        std::string error;
        std::optional<sculpt::StrokeFixture> fixture;
        if (file.open(QIODevice::ReadOnly)) {
            fixture = sculpt::parseStrokeFixture(file.readAll().toStdString(), error);
        }
        if (fixture && !fixture->after.empty()) { // "brush_sculpt.json" -> "sculpt"
            baseline = QString::fromStdString(fixture->after).section(QLatin1Char('.'), 0, 0).mid(6);
        }
        m_baselines.insert(id, baseline); // a fixture that cannot be read fails in show()
    }
    return m_baselines.value(id);
}

int GoldenBrushTest::nextIndex() {
    for (std::size_t k = 0; k < sculpt::kBrushKindCount; ++k) {
        if (static_cast<sculpt::BrushKind>(k) == sculpt::BrushKind::Freeze) {
            continue; // no golden image: it moves nothing
        }
        if (!m_images.contains(idOf(k)) && m_images.contains(baselineOf(k))) {
            return static_cast<int>(k);
        }
    }
    return -1;
}

void GoldenBrushTest::finish(SmokeResult result, const QString& message) {
    if (m_finished) {
        return;
    }
    m_finished = true;
    m_watchdog.stop();
    reportSmokeResult(result, message);
    QCoreApplication::exit(static_cast<int>(result));
}

} // namespace cre::app
