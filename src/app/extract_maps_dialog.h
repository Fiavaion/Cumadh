#pragma once

// The Extract Texture Maps dialog (MUDBOX_PARITY §6; PRD M4 "Map extraction"; ADR-016,
// ADR-017). Every §6 option, each control labelled with its section:
//   - Target model: an object and its level (§6 "Target: same mesh at lower level or a
//     different object (target mesh with UVs)"), Smooth Target Model and Smooth Target UVs
//     (§6 "smooth target UVs (yes/no)"; ADR-016);
//   - Source: the same object at a higher level, or another object at its shown level (§6
//     "Source: mesh + level (high)");
//   - Method: Subdivision or Ray Casting (ADR-016), search distance with Best Guess (§6
//     "search distance (best guess + manual)") and the sample choice (Closest, Furthest
//     outside, Furthest inside);
//   - Maps, any number in one job (§6 "each addable in one job"): Normal (tangent or object
//     space, flip green (Y) / flip red: §6 "flip Y/normal channels toggles"), Displacement
//     (midpoint, scale, normalise), Vector Displacement (§6 "Absolute Tangent (default),
//     Tangent (relative), Object, World"), Ambient Occlusion and Cavity (rays, distance);
//   - Output: image size 512-8192 per UDIM tile (§6 "image size (512-8192, UDIM per
//     tile)"), antialiasing 1x/2x/4x, edge padding, UDIM tiles (all the UVs use, or a
//     list), bit depth 8/16/32 and format EXR/TIFF/PNG (§6), output folder and base name,
//     with the file names it gives shown; "Apply normal map to the material" (§6
//     "Preview: Apply to material toggle").
// Keyboard: every control has a mnemonic or is in the tab order; the dialog scrolls to
// keep the focused control in view (scroll_focus.h); OK refuses (with a message beside
// the buttons) a choice that cannot run: no map, a source level not above the target,
// PNG at 32 bits. A target without UVs turns Extract off, with the way to get UVs shown.

#include "bake/bake_maps.h"

#include <QDialog>
#include <QString>
#include <QStringList>

#include <cstddef>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace cumadh::app {

class LengthSpinBox;

// One scene object as the dialog offers it.
struct ExtractObject {
    QString name;
    std::size_t levels = 1; // level count (the base is level 0)
    std::size_t activeLevel = 0;
    bool hasUvs = false;
};

enum class MapDepth { Bits8, Bits16, Bits32 };
enum class MapFormat { Exr, Tiff, Png };

struct ExtractRequest {
    std::size_t targetObject = 0;
    std::size_t targetLevel = 0;
    bool sourceIsOtherObject = false;
    std::size_t sourceObject = 0;
    std::size_t sourceLevel = 1;
    bake::BakeSettings settings; // method, smoothing, search, sampling, size, tiles, maps
    MapDepth depth = MapDepth::Bits32;
    MapFormat format = MapFormat::Exr;
    QString folder;
    QString baseName;
    bool applyNormalToMaterial = true;
};

// "<base>_<map>.<UDIM>.<ext>" for a map of `request`.
QString mapFileName(const ExtractRequest& request, const bake::MapRequest& map);
// The map's part of the file name ("normal_tangent", "vdm_absolute_tangent", "ao", ...).
QString mapFileId(const bake::MapRequest& map);

class ExtractMapsDialog final : public QDialog {
    Q_OBJECT

  public:
    ExtractMapsDialog(std::vector<ExtractObject> objects, std::size_t current, QString folder,
                      QWidget* parent);

    ExtractRequest request() const;
    // Why the choices cannot run, or empty.
    QString problem() const;

    void accept() override;

  private:
    void syncControls();
    void browse();

    std::vector<ExtractObject> m_objects;
    QComboBox* m_target = nullptr;
    QSpinBox* m_targetLevel = nullptr;
    QCheckBox* m_smoothTarget = nullptr;
    QCheckBox* m_smoothUvs = nullptr;
    QComboBox* m_sourceKind = nullptr;
    QComboBox* m_source = nullptr;
    QSpinBox* m_sourceLevel = nullptr;
    QComboBox* m_method = nullptr;
    QCheckBox* m_bestGuess = nullptr;
    LengthSpinBox* m_searchDistance = nullptr; // world lengths, in the Preferences' units
    QComboBox* m_choice = nullptr;
    QCheckBox* m_normal = nullptr;
    QComboBox* m_normalSpace = nullptr;
    QCheckBox* m_flipGreen = nullptr;
    QCheckBox* m_flipRed = nullptr;
    QCheckBox* m_displacement = nullptr;
    QDoubleSpinBox* m_midpoint = nullptr;
    QDoubleSpinBox* m_scale = nullptr;
    QCheckBox* m_normalise = nullptr;
    QCheckBox* m_vector = nullptr;
    QComboBox* m_vectorSpace = nullptr;
    QCheckBox* m_ambient = nullptr;
    QSpinBox* m_ambientRays = nullptr;
    LengthSpinBox* m_ambientDistance = nullptr;
    QCheckBox* m_cavity = nullptr;
    QSpinBox* m_cavityRays = nullptr;
    LengthSpinBox* m_cavityDistance = nullptr;
    QComboBox* m_size = nullptr;
    QComboBox* m_antialiasing = nullptr;
    QSpinBox* m_padding = nullptr;
    QLineEdit* m_udims = nullptr;
    QComboBox* m_depth = nullptr;
    QComboBox* m_format = nullptr;
    QLineEdit* m_folder = nullptr;
    QLineEdit* m_baseName = nullptr;
    QLabel* m_names = nullptr;
    QCheckBox* m_applyToMaterial = nullptr;
    QLabel* m_problem = nullptr;
    QPushButton* m_extract = nullptr; // off while the target has no UVs
};

} // namespace cumadh::app
