#pragma once

// The Remesh dialog (Mesh > Remesh…; PRD M5 "QuadriFlow integration: target polycount,
// adaptive density, preserve sharp edges, symmetry, keep-freeze-as-boundary"; ADR-024).
// Cumadh extension, PRD M5: Mudbox has no remesher, so no MUDBOX_PARITY section applies.
//
// The model and the level remeshed (the highest by default: its surface is what the new
// mesh's levels reproduce), the quads wanted, the options, and how many levels to rebuild
// (none by default, so the new mesh has the quads asked for; automatic: enough for the top
// level to hold the source's detail; or 1 to 6), and whether to follow
// the model's guide curves and how much denser to make the quads along them (PRD M5 "curve
// density influence", ADR-026). Below the target, the memory the remesh is estimated to take,
// updated as the target or level changes; the target is capped at the largest the memory budget
// holds (TD-063; the core still refuses what does not fit). A note says what a
// remesh does to sculpt layers, the freeze mask and paint, and that Undo takes it all back.
// Keyboard: every control has a mnemonic or is in the tab order; the options' check boxes
// say what they do in their accessible descriptions.

#include "remesh/remesh_options.h"

#include <QDialog>
#include <QString>

#include <cstddef>
#include <cstdint>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;

namespace cumadh::app {

// One scene object as the dialog offers it.
struct RemeshObject {
    QString name;
    std::size_t levels = 1; // level count (the base is level 0)
    std::size_t activeLevel = 0;
    bool frozen = false;                 // the highest level has a freeze mask
    std::size_t guideCurves = 0;         // guide curves on its base (ADR-026)
    remesh::MirrorPlane localX{0, 0.0f}; // the object's local planes (ADR-012: the base's centre)
    remesh::MirrorPlane localY{1, 0.0f};
    remesh::MirrorPlane localZ{2, 0.0f};
    // Memory (TD-063), per level: the triangles a remesh works on and the bytes of its copy of
    // the level; and what the budget already holds for the object (its mesh and the history).
    // Without them no estimate is shown and the target is not capped.
    std::vector<uint64_t> levelTriangles;
    std::vector<uint64_t> levelSourceBytes;
    uint64_t heldBytes = 0;
};

struct RemeshRequest {
    std::size_t object = 0;
    remesh::RemeshOptions options;
    // Follow the object's guide curves (ADR-026): the remesh controller evaluates them on the
    // source level into options.guideCurves.
    bool useGuides = true;
};

class RemeshDialog final : public QDialog {
    Q_OBJECT

  public:
    // budgetBytes: the levels' CPU memory budget (0: none, nothing capped).
    RemeshDialog(std::vector<RemeshObject> objects, std::size_t current, uint64_t budgetBytes,
                 QWidget* parent);

    RemeshRequest request() const;

  private:
    void objectChanged();
    // Caps the target at what the budget holds for the chosen object and level, then
    // updateEstimate.
    void updateTargetCap();
    void updateEstimate();

    std::vector<RemeshObject> m_objects;
    uint64_t m_budget = 0;
    uint32_t m_cap = 0; // the largest target the budget holds (updateTargetCap); 0: none fits
    QComboBox* m_object = nullptr;
    QSpinBox* m_level = nullptr;
    QSpinBox* m_faces = nullptr;
    QLabel* m_estimate = nullptr;
    QCheckBox* m_adaptive = nullptr;
    QCheckBox* m_sharp = nullptr;
    QComboBox* m_symmetry = nullptr;
    QCheckBox* m_frozen = nullptr;
    QCheckBox* m_guides = nullptr;
    QDoubleSpinBox* m_guideDensity = nullptr;
    QComboBox* m_levels = nullptr; // its items' data: the level count, -1 automatic
};

} // namespace cumadh::app
