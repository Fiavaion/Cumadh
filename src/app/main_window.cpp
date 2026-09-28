#include "app/main_window.h"

#include "app/qt_paths.h"
#include "app/viewport/vulkan_viewport.h"
#include "core/mesh/mesh.h"
#include "core/mesh/triangulate.h"
#include "io/import.h"

#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeySequence>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QStringList>
#include <QVulkanInstance>
#include <QWidget>

#include <spdlog/spdlog.h>

#include <memory>

namespace cre::app {

MainWindow::MainWindow(QVulkanInstance* vulkan) : m_viewport(new VulkanViewport) {
    setWindowTitle(QStringLiteral("Cré"));
    resize(1280, 800);

    m_viewport->setVulkanInstance(vulkan);
    // The container takes ownership of the QVulkanWindow and sizes it with the layout.
    QWidget* container = QWidget::createWindowContainer(m_viewport, this);
    container->setAccessibleName(tr("3D viewport"));
    container->setFocusPolicy(Qt::StrongFocus);
    setCentralWidget(container);
    connect(m_viewport, &VulkanViewport::renderError, this, &MainWindow::showRenderError);

    createMenus();
    statusBar()->showMessage(tr("Ready"));
}

void MainWindow::createMenus() {
    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
    QAction* importAction = fileMenu->addAction(tr("&Import…"), this, &MainWindow::importMeshWithDialog);
    importAction->setObjectName(QStringLiteral("file.import"));
    importAction->setShortcut(QKeySequence(tr("Ctrl+I")));
    importAction->setStatusTip(tr("Open a mesh file and show it in the viewport"));
    fileMenu->addSeparator();
    QAction* quitAction = fileMenu->addAction(tr("&Quit"), QKeySequence::Quit, this, &QWidget::close);
    quitAction->setObjectName(QStringLiteral("file.quit"));

    // Display toggles (MUDBOX_PARITY §10). Wireframe's default hotkey W is from §8.
    const auto addToggle = [this](QMenu* menu, const QString& id, const QString& text,
                                  const QString& shortcut, bool checked) {
        QAction* action = menu->addAction(text);
        action->setObjectName(id);
        action->setCheckable(true);
        action->setChecked(checked);
        if (!shortcut.isEmpty()) {
            action->setShortcut(QKeySequence(shortcut));
        }
        connect(action, &QAction::toggled, this, &MainWindow::syncDisplayOptions);
        return action;
    };
    const render::DisplayOptions defaults = m_viewport->displayOptions();
    QMenu* viewMenu = menuBar()->addMenu(tr("&View"));
    m_wireframeAction =
        addToggle(viewMenu, QStringLiteral("view.wireframe"), tr("&Wireframe"), tr("W"), defaults.wireframe);
    m_gridAction = addToggle(viewMenu, QStringLiteral("view.grid"), tr("&Grid"), tr("G"), defaults.grid);
    m_groundPlaneAction = addToggle(viewMenu, QStringLiteral("view.groundPlane"), tr("Ground &Plane"),
                                    QString(), defaults.groundPlane);
    viewMenu->addSeparator();
    m_orthographicAction =
        addToggle(viewMenu, QStringLiteral("view.orthographic"), tr("&Orthographic"), QString(), false);
    m_wireframeAction->setStatusTip(tr("Show the mesh's polygon edges"));
    m_gridAction->setStatusTip(tr("Show grid lines on the ground"));
    m_groundPlaneAction->setStatusTip(tr("Show the ground plane"));
    m_orthographicAction->setStatusTip(tr("Switch between perspective and orthographic projection"));
}

void MainWindow::syncDisplayOptions() {
    render::DisplayOptions options;
    options.wireframe = m_wireframeAction->isChecked();
    options.grid = m_gridAction->isChecked();
    options.groundPlane = m_groundPlaneAction->isChecked();
    m_viewport->setDisplayOptions(options);
    m_viewport->camera().projection =
        m_orthographicAction->isChecked() ? ProjectionMode::Orthographic : ProjectionMode::Perspective;
    m_viewport->requestUpdate();
}

void MainWindow::importMeshWithDialog() {
    // "All supported meshes (*.obj *.ply)" followed by one entry per format.
    QStringList allPatterns;
    QStringList filters;
    for (const io::ImportFormat& format : io::importFormats()) {
        const QString pattern = QStringLiteral("*") + QString::fromUtf8(format.extension);
        allPatterns << pattern;
        filters << QStringLiteral("%1 (%2)").arg(QString::fromUtf8(format.name), pattern);
    }
    filters.prepend(tr("All supported meshes (%1)").arg(allPatterns.join(QLatin1Char(' '))));

    const QString path = QFileDialog::getOpenFileName(this, tr("Import Mesh"), m_lastImportDirectory,
                                                      filters.join(QStringLiteral(";;")));
    if (path.isEmpty()) {
        return;
    }
    m_lastImportDirectory = QFileInfo(path).absolutePath();
    QString error;
    if (!importMeshFile(path, &error)) {
        QMessageBox::warning(this, tr("Import Mesh"), error);
    }
}

bool MainWindow::importMeshFile(const QString& path, QString* error) {
    const QString fileName = QFileInfo(path).fileName();
    statusBar()->showMessage(tr("Importing %1…").arg(fileName));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QElapsedTimer timer;
    timer.start();

    io::MeshReadResult result = io::importMesh(toPath(path));
    const double readSeconds = static_cast<double>(timer.elapsed()) / 1000.0;
    bool ok = result.ok();
    QString message;
    if (!ok) {
        message = tr("Could not import %1: %2").arg(fileName, QString::fromStdString(result.error));
    } else {
        auto mesh = std::make_shared<const Mesh>(std::move(result.mesh));
        const uint64_t triangles = triangleCount(*mesh);
        const uint32_t vertices = mesh->vertexCount();
        ok = m_viewport->setMesh(std::move(mesh), &message);
        const double totalSeconds = static_cast<double>(timer.elapsed()) / 1000.0;
        spdlog::info("Imported {}: {} vertices, {} triangles; read in {:.2f} s, displayed after {:.2f} s",
                     fileName.toStdString(), vertices, triangles, readSeconds, totalSeconds);
        if (ok) {
            message = tr("%1: %2 vertices, %3 triangles, imported in %4 s")
                          .arg(fileName)
                          .arg(QLocale().toString(vertices))
                          .arg(QLocale().toString(static_cast<qulonglong>(triangles)))
                          .arg(QLocale().toString(totalSeconds, 'f', 1));
        }
    }

    QApplication::restoreOverrideCursor();
    statusBar()->showMessage(message);
    setWindowTitle(ok ? tr("%1 - Cré").arg(fileName) : QStringLiteral("Cré"));
    if (!ok && error != nullptr) {
        *error = message;
    }
    return ok;
}

void MainWindow::showRenderError(const QString& message) {
    statusBar()->showMessage(message);
    // Window-modal but not blocking: the event loop (and `cre --smoke`) keeps running.
    auto* box = new QMessageBox(QMessageBox::Critical, tr("Viewport"), message, QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

} // namespace cre::app
