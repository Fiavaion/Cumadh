#pragma once

#include <QMainWindow>

class QAction;
class QVulkanInstance;

namespace cre::app {

class VulkanViewport;

// The application shell: the Vulkan viewport, the File and View menus and a status
// bar. Docks, toolbars and panels arrive with the milestones that need them.
//
// Every command is a QAction with a stable object name (e.g. "view.wireframe"), so
// the hotkey system can find and remap it.
class MainWindow final : public QMainWindow {
    Q_OBJECT

  public:
    explicit MainWindow(QVulkanInstance* vulkan);

    VulkanViewport* viewport() const { return m_viewport; }

    // Reads a mesh file (format chosen by extension, io/import.h) and shows it.
    // Returns false and sets `error` (user-readable) on failure.
    bool importMeshFile(const QString& path, QString* error);

  private:
    void createMenus();
    void importMeshWithDialog();
    void syncDisplayOptions();
    void showRenderError(const QString& message);

    VulkanViewport* m_viewport; // owned by its window container
    QAction* m_wireframeAction = nullptr;
    QAction* m_gridAction = nullptr;
    QAction* m_groundPlaneAction = nullptr;
    QAction* m_orthographicAction = nullptr;
    QString m_lastImportDirectory;
};

} // namespace cre::app
