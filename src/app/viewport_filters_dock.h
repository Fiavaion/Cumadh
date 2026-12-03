#pragma once

// The Viewport Filters panel (MUDBOX_PARITY §1 "Viewport Filters" window, §10 "Viewport
// display and filters"; ADR-035): the shading mode, the matcap library as thumbnails with
// their names, the wireframe overlay, and the Ambient Occlusion and Cavity filters with their
// settings. Closed by default; Windows > Viewport Filters Panel opens it in the right column's
// tab group (layout_presets.h).
//
// The shading, wireframe and filter switches are the View menu's commands (QActions in the
// hotkey system): the panel's controls trigger them and follow their state, so a key, the
// menu and the panel are one setting. The matcap and the filters' numbers go to the
// ViewModesController.

#include <QDockWidget>

class QAction;
class QCheckBox;
class QListWidget;
class QRadioButton;
class QSpinBox;

namespace cumadh::app {

class LightingController;
class ViewModesController;

class ViewportFiltersDock final : public QDockWidget {
    Q_OBJECT

  public:
    struct Actions {
        QAction* matcap = nullptr; // view.shadingMatcap
        QAction* lit = nullptr;    // view.litShading
        QAction* flat = nullptr;   // view.shadingFlat
        QAction* wireframe = nullptr;
        QAction* ambientOcclusion = nullptr;
        QAction* cavity = nullptr;
    };

    ViewportFiltersDock(ViewModesController* viewModes, LightingController* lighting, const Actions& actions,
                        QWidget* parent);

  private:
    void sync();

    ViewModesController* m_viewModes;
    LightingController* m_lighting;
    Actions m_actions;
    QRadioButton* m_matcap = nullptr;
    QRadioButton* m_lit = nullptr;
    QRadioButton* m_flat = nullptr;
    QListWidget* m_matcaps = nullptr;
    QCheckBox* m_wireframe = nullptr;
    QCheckBox* m_ambientOcclusion = nullptr;
    QSpinBox* m_aoStrength = nullptr;
    QSpinBox* m_aoRadius = nullptr;
    QCheckBox* m_cavity = nullptr;
    QSpinBox* m_cavityStrength = nullptr;
};

// The library's names, in kMatcapStyles order, for the menu and the panel.
QString matcapDisplayName(int index);

} // namespace cumadh::app
