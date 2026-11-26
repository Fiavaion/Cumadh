#pragma once

// The Import Displacement Map as Layer dialog (MUDBOX_PARITY §6 "Vector displacement
// round-trip: ... import applies a scalar/vector map back to a level as a new layer";
// ADR-031; bake/displacement_layer.h). The options of one import onto the current object:
//
//   Map file      an EXR, TIFF or PNG image, or one tile of a UDIM set (the set is read);
//                 Browse… picks it, or it is typed or pasted (surrounding quotes, as
//                 "Copy as path" adds, are dropped; Enter here takes the path and does
//                 not import); a file named the way
//                 Extract Texture Maps names its maps ("_vdm_absolute_tangent",
//                 "_displacement") sets the type; so does its channel count (1:
//                 Displacement; 3 or more: vector, absolute tangent, unless the name
//                 says which space)
//   Type          Displacement (scalar, along the normal) or Vector Displacement in
//                 absolute tangent, relative tangent (Cumadh's own) or object/world space
//   Midpoint      the map value that means "no displacement": 0 for 32-bit maps, 0.5 for
//                 most 8 and 16-bit ones
//   Scale         what one unit of the map is in object units (negative inverts)
//   Made on level the level the map was extracted against (Mudbox and Cumadh: level 0)
//   Apply to level  the level the new layer goes on (above the base and that level)
//   Smooth UVs    as at extraction ("Smooth Target UVs", on by default in Mudbox and Cumadh)
//   Layer name    the new layer's name (the file's name unless typed)
//
// Every field has a label with a mnemonic as its buddy, so each is reachable by keyboard
// and named for screen readers; Import is disabled until a file is given.

#include "bake/displacement_layer.h"

#include <QDialog>
#include <QString>

#include <cstddef>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace cumadh::app {

struct DisplacementImportRequest {
    std::size_t object = 0;
    QString path; // one image, or a pattern with <UDIM>
    bake::DisplacementLayerSettings settings;
    QString layerName;
};

class DisplacementImportDialog final : public QDialog {
    Q_OBJECT

  public:
    // `levels`: the object's level count (at least 2); `shownLevel`: the level it shows.
    DisplacementImportDialog(const QString& objectName, std::size_t levels, std::size_t shownLevel,
                             const QString& folder, QWidget* parent);

    // The request for object 0 (the caller sets the object).
    DisplacementImportRequest request() const;
    // Sets the map file as if browsed to (the type follows its name and its channel count,
    // the layer name too while not typed).
    void setPath(const QString& path);
    // Shows why the map was not imported above the buttons (empty: hides it). The
    // controller calls it when an import from this dialog fails, then opens the dialog again.
    void showProblem(const QString& text);

    // Import: refused, with the reason shown and the dialog left open, for a file that is
    // not there or a one- or two-channel map given a vector type.
    void accept() override;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    void browse();
    // Detects the type of a typed or pasted path as setPath() does for a browsed one, once
    // per path (on Enter, leaving the field, or Import).
    void detectTypedPath();
    void syncControls();
    QString problem() const; // why Import cannot run, or empty

    QString m_folder;
    bool m_nameTyped = false;
    QString m_detectedPath; // the path the type was last detected for
    int m_channels = 0;     // of the file browsed to (0: not known)
    QLabel* m_problem = nullptr;
    QLineEdit* m_path = nullptr;
    QComboBox* m_type = nullptr;
    QDoubleSpinBox* m_midpoint = nullptr;
    QDoubleSpinBox* m_scale = nullptr;
    QSpinBox* m_baseLevel = nullptr;
    QSpinBox* m_level = nullptr;
    QCheckBox* m_smoothUvs = nullptr;
    QLineEdit* m_name = nullptr;
    QPushButton* m_import = nullptr;
};

} // namespace cumadh::app
