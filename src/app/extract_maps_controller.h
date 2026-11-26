#pragma once

// Mesh > Extract Texture Maps… (MUDBOX_PARITY §6; PRD M4 "Map extraction ... UDIM
// output; EXR/TIFF/PNG"; ADR-016, ADR-017): the dialog (extract_maps_dialog.h), then
// bake::bakeMaps on a worker with progress and Cancel (background_job.h), then every
// map's tiles written with io::writeImage as "<base>_<map>.<UDIM>.<ext>" (io/image/
// udim.h), at the bit depth chosen: 8 and 16 bits as integers (values clamped to 0-1,
// said in the report for displacement maps that leave it), 16-bit EXR as half floats,
// 32 bits as floats. With "Apply the normal map to the material" (§6 "Preview: Apply to
// material toggle") a tangent-space normal map becomes the target's material's Normal
// texture (its tile set when it has several tiles; DirectX green sets the material's
// flip-green flag), as Mudbox does.
//
// The bake reads the target and source levels, which must be current (shown since their
// last edit below): otherwise it is refused with the level to show. Like Save it waits
// for strokes and level jobs (the M2 B2 rule), holds the viewport's mesh lock while it
// reads the meshes, and its progress dialog keeps the window idle.

#include "app/extract_maps_dialog.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

class QWidget;

namespace cumadh::app {

class BackgroundJob;
class MaterialController;
class ObjectsDock;
class VulkanViewport;

class ExtractMapsController final : public QObject {
    Q_OBJECT

  public:
    ExtractMapsController(QWidget* window, VulkanViewport* viewport, ObjectsDock* objects,
                          MaterialController* materials, std::function<QString()> refusal);

    // Opens the dialog (window-modal, not blocking); OK runs the extraction.
    void showDialog();
    // Runs one extraction; finished() reports it.
    void run(const ExtractRequest& request);

    bool busy() const { return m_job != nullptr; }
    void shutDown();

  signals:
    void message(const QString& text);
    void finished(bool ok, const QString& message, const QStringList& files);

  private:
    QWidget* m_window;
    VulkanViewport* m_viewport;
    ObjectsDock* m_objects;
    MaterialController* m_materials;
    std::function<QString()> m_refusal;
    QPointer<BackgroundJob> m_job;
};

} // namespace cumadh::app
