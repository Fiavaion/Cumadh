#pragma once

// The viewport's stencil (MUDBOX_PARITY §5 "Stencils (screen-projected)", §8 Q and S):
// one active stencil at a time, chosen from the stencil library (alpha_shelf.h), with
// its Opacity, Invert and Tile, shown or hidden, and placed on screen.
//
//   - Shown, it is drawn over the viewport by the render thread (render/stencil_overlay.h)
//     and every stroke is modulated by it (sculpt/dab_alpha.h: strokeStencil() goes into
//     each stroke's settings). Hidden (§8 Q, "Show Stencil"), it neither shows nor acts.
//   - §5/§8 "move S+LMB, rotate S+MMB, scale S+RMB": the "Transform Stencil" command
//     (default S, remappable like every hotkey) arms a drag while its key is held; a
//     press in the viewport then drags the stencil instead of sculpting or navigating
//     (left moves, middle rotates, right scales; a pen tip moves), through
//     sculpt::dragStencil, until the button is released. Releasing the key disarms it.
//   - Choosing a stencil fits it to the viewport, unrotated (sculpt::fitStencil);
//     "Fit Stencil to View" does the same for the current one.
//   - "Lock to camera" (§5) is stored with the options but not acted on yet: the stencil
//     stays where it is on screen as the camera moves (docs/STATUS.md M3, open).
//
// The placement is the viewport's, in its logical pixels, as the pointer samples the
// strokes read: a stroke projects each vertex through its camera into those pixels.

#include "render/stencil_overlay.h"
#include "sculpt/dab_alpha.h"
#include "sculpt/stencil.h"

#include <QObject>
#include <QString>

#include <memory>

class QAction;

namespace cre::app {

class AlphaShelf;
class VulkanViewport;

class StencilController final : public QObject {
    Q_OBJECT

  public:
    StencilController(VulkanViewport* viewport, AlphaShelf* library, QObject* parent);
    ~StencilController() override;

    // The command whose key, while held, arms the transform drag (§8 S).
    void setTransformAction(QAction* action);

    // The stencil called `name` in the library (fitted to the view); empty: none.
    // False if there is no such stencil.
    bool choose(const QString& name);
    const QString& name() const { return m_name; }
    bool hasStencil() const { return m_image != nullptr; }

    bool visible() const { return m_visible; }
    void setVisible(bool visible);
    const sculpt::StencilOptions& options() const { return m_options; }
    void setOpacity(float opacity); // 0..1
    void setInvert(bool invert);
    void setTile(bool tile);
    void setLockToCamera(bool lock);

    const sculpt::StencilPlacement& placement() const { return m_placement; }
    void setPlacement(const sculpt::StencilPlacement& placement);
    // Whole and centred in the viewport, unrotated.
    void fitToView();

    // §8 S held: the next drag in the viewport transforms the stencil.
    void armTransform();
    void disarmTransform();
    bool transformArmed() const { return m_armed; }
    // One transform drag step (also what the viewport's drags call).
    void drag(sculpt::StencilDrag mode, Vec2 delta);

    // The stencil every stroke is drawn through (inactive when hidden or none).
    sculpt::StrokeStencil strokeStencil() const;

  signals:
    // Anything above changed (the panel syncs from here).
    void changed();
    void message(const QString& text);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void update();
    bool isTransformKey(const QEvent* event) const;

    VulkanViewport* m_viewport;
    AlphaShelf* m_library;
    QAction* m_transformAction = nullptr;
    QString m_name;
    std::shared_ptr<const sculpt::AlphaImage> m_image;
    std::shared_ptr<const render::OverlayImage> m_overlayImage;
    sculpt::StencilOptions m_options;
    sculpt::StencilPlacement m_placement;
    bool m_visible = true;
    bool m_armed = false;
    bool m_keyHeld = false;
    bool m_dragging = false;
    sculpt::StencilDrag m_mode = sculpt::StencilDrag::Move;
    Vec2 m_last;
};

} // namespace cre::app
