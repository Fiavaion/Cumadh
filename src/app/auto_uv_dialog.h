#pragma once

// The Auto UV dialog (PRD M5 "xatlas integration: auto unwrap, protect/attract painting,
// seam painting, symmetry unwrap, packing with margin, UDIM distribution"; MUDBOX_PARITY
// §13: xatlas auto-UV supersedes Mudbox's Quick UV mapping dialog; ADR-025, ADR-034): the
// options of one unwrap of the current object.
//
//   Method         Few seams (one chart per piece, the default) or Charts (xatlas's charts)
//   Keep seams off the front  few seams: seams go round the side the Front view looks at
//   Texture size   the resolution the margin is measured at (512 to 8192 texels a tile)
//   Margin         texels kept free between charts at that size
//   UDIM tiles     how many tiles (1001 upwards) the charts are spread over
//   Symmetry       Off, X, Y or Z: unwrap one half and mirror it (the sculpt mirror's axis
//                  by default)
//   Protect / attract strength  how strongly the painted controls steer the seams
//   Density strength  how many times the texels per unit length painted Density gets
//
// The dialog also says which controls are painted on the object (they are painted with
// the Freeze brush and stored from Mesh > UV, see uv_controller.h). Every field has a
// label with a mnemonic as its buddy, so each is reachable by keyboard and named for
// screen readers.

#include "uv/unwrap.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;

namespace cumadh::app {

class AutoUvDialog final : public QDialog {
    Q_OBJECT

  public:
    // `controls`: a sentence on the painted controls, shown above the buttons.
    AutoUvDialog(const QString& objectName, const uv::UnwrapOptions& options, const QString& controls,
                 QWidget* parent);

    uv::UnwrapOptions options() const;

    // The texture sizes offered.
    static constexpr int kSizes[] = {512, 1024, 2048, 4096, 8192};

  private:
    QComboBox* m_method = nullptr;
    QCheckBox* m_front = nullptr;
    QComboBox* m_size = nullptr;
    QSpinBox* m_margin = nullptr;
    QSpinBox* m_tiles = nullptr;
    QComboBox* m_symmetry = nullptr;
    QSpinBox* m_strength = nullptr;
    QDoubleSpinBox* m_density = nullptr;
};

} // namespace cumadh::app
