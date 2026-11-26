#pragma once

// The Material panel (PRD M4 "Mudbox-style material panel"; MUDBOX_PARITY §9 channels,
// §1 "Material Presets"; ADR-018).
//
//   Object         the object whose material is shown (the Objects panel's current row)
//   channel list   Diffuse, Specular, Gloss, Bump, Normal, Reflection, Emissive; each row's
//                  check box turns the channel on or off (off: the default material's
//                  value there); the current row is the channel edited below
//   Colour         colour channels: a button with the colour's swatch and its sRGB value,
//                  which opens a colour picker (the material keeps linear values)
//   Value          one-value channels (gloss, reflection): 0..1
//   Texture        the file or UDIM set, with Load Texture… and Clear Texture
//   Height / Strength / Intensity   bump height, normal strength, emissive intensity
//   Flip green     normal maps whose Y points down (DirectX convention)
//   Load Material…, Save Material…, Reload Textures
//
// Materials show in the lit shading mode (View > Lit Shading, MUDBOX_PARITY §10); a line
// says so while the matcap is shown. Every control is a Tab stop with a name; keys
// without Ctrl or Alt stay with the focused control (widget_keys.h); the list has Cumadh's
// item delegate (focus frame, check boxes on selected rows; item_delegate.h); the panel
// scrolls and keeps focus in view (scroll_focus.h).

#include "core/material/material.h"

#include <QDockWidget>

#include <functional>

class QCheckBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QListWidget;
class QPushButton;

namespace cumadh::app {

class ColourButton;
class LightingController;
class MaterialController;

class MaterialDock final : public QDockWidget {
    Q_OBJECT

  public:
    MaterialDock(MaterialController* materials, LightingController* lighting, QWidget* parent);

    QListWidget* channelList() const { return m_channels; }
    ColourButton* colourButton() const { return m_colour; }
    QDoubleSpinBox* valueBox() const { return m_value; }
    QDoubleSpinBox* amountBox() const { return m_amount; }

    // The channel the row `row` of the list edits.
    static MaterialChannel channelAt(int row) { return static_cast<MaterialChannel>(row); }

  private:
    MaterialChannel currentChannel() const;
    void sync();
    void edit(const std::function<void(Material&)>& change);
    void loadTexture();
    void loadMaterial();
    void saveMaterial();

    MaterialController* m_materials;
    LightingController* m_lighting;
    QLabel* m_object = nullptr;
    QListWidget* m_channels = nullptr;
    QFormLayout* m_form = nullptr;
    ColourButton* m_colour = nullptr;
    QDoubleSpinBox* m_value = nullptr;
    QLabel* m_texture = nullptr;
    QPushButton* m_loadTexture = nullptr;
    QPushButton* m_clearTexture = nullptr;
    QLabel* m_amountLabel = nullptr;
    QDoubleSpinBox* m_amount = nullptr;
    QCheckBox* m_flipGreen = nullptr;
    QLabel* m_hint = nullptr;
    QString m_lastDirectory;
};

} // namespace cumadh::app
