#pragma once

// The Lights panel (PRD M4 "lights (3 point + IBL); image-based lighting from EXR";
// MUDBOX_PARITY §10 "Lighting: 3-point default, IBL from EXR, light presets panel",
// "Tone Mapping", §1 "Lighting Presets"; ADR-018).
//
//   Lit shading (PBR)     the View > Lit Shading command (its key, L by default)
//   Key, Fill, Rim        each light: on/off (its group's check box), colour, intensity,
//                         azimuth and elevation in degrees
//   Lights follow the camera   directions relative to the view (on) or the world (off)
//   Environment           the image shown (name), Load Environment…, Default Studio,
//                         rotation in degrees and intensity
//   Exposure, Tone mapping
//   Load Lights…, Save Lights…   light presets as JSON files
//
// Every control is a Tab stop with a name; keys without Ctrl or Alt stay with the focused
// control (widget_keys.h); the panel scrolls and keeps focus in view (scroll_focus.h).

#include "core/material/light_rig.h"

#include <QDockWidget>

#include <array>
#include <functional>

class QAction;
class QCheckBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;

namespace cumadh::app {

class ColourButton;
class LightingController;

class LightsDock final : public QDockWidget {
    Q_OBJECT

  public:
    // `litAction`: the checkable View > Lit Shading command.
    LightsDock(LightingController* lighting, QAction* litAction, QWidget* parent);

    QCheckBox* litBox() const { return m_lit; }
    QDoubleSpinBox* exposureBox() const { return m_exposure; }

  private:
    struct LightControls {
        QGroupBox* group = nullptr;
        ColourButton* colour = nullptr;
        QDoubleSpinBox* intensity = nullptr;
        QDoubleSpinBox* azimuth = nullptr;
        QDoubleSpinBox* elevation = nullptr;
    };

    QGroupBox* makeLight(RigLight light, const QString& title, QWidget* parent);
    void sync();
    void edit(const std::function<void(LightRig&)>& change);
    void loadEnvironment();
    void loadRig();
    void saveRig();

    LightingController* m_lighting;
    QCheckBox* m_lit = nullptr;
    std::array<LightControls, kRigLightCount> m_lights{};
    QCheckBox* m_follow = nullptr;
    QLabel* m_environment = nullptr;
    QDoubleSpinBox* m_rotation = nullptr;
    QDoubleSpinBox* m_environmentIntensity = nullptr;
    QDoubleSpinBox* m_exposure = nullptr;
    QCheckBox* m_toneMapping = nullptr;
    QString m_lastDirectory;
};

} // namespace cumadh::app
