#include "app/main_window.h"

#include "app/viewport/vulkan_viewport.h"

#include <QKeySequence>
#include <QMenu>
#include <QMenuBar>
#include <QVulkanInstance>
#include <QWidget>

namespace cre::app {

MainWindow::MainWindow(QVulkanInstance* vulkan) : m_viewport(new VulkanViewport) {
    setWindowTitle(QStringLiteral("Cré"));
    resize(1280, 800);

    m_viewport->setVulkanInstance(vulkan);
    // The container takes ownership of the QVulkanWindow and sizes it with the layout.
    QWidget* container = QWidget::createWindowContainer(m_viewport, this);
    container->setAccessibleName(tr("3D viewport"));
    setCentralWidget(container);

    QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
    fileMenu->addAction(tr("&Quit"), QKeySequence::Quit, this, &QWidget::close);
}

} // namespace cre::app
