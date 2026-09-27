#pragma once

#include <QMainWindow>

class QVulkanInstance;

namespace cre::app {

class VulkanViewport;

// The application shell. In M0 it holds only the Vulkan viewport and a File menu;
// docks, toolbars and panels arrive with the milestones that need them.
class MainWindow final : public QMainWindow {
    Q_OBJECT

  public:
    explicit MainWindow(QVulkanInstance* vulkan);

    VulkanViewport* viewport() const { return m_viewport; }

  private:
    VulkanViewport* m_viewport; // owned by its window container
};

} // namespace cre::app
