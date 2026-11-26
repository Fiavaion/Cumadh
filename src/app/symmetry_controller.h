#pragma once

// The UI-thread half of sculpt symmetry (MUDBOX_PARITY §3 "Mirror (Off/X/Y/Z/Local/
// Tangent/Topological)", §8 "X / Y / Z mirror axis toggles"; PRD M2; ADR-012).
//
// It holds the Mirror choice and, per scene object, what the choice needs beyond an
// axis:
//   Local        the object's centre, taken from its base mesh's bounds the first time
//                a stroke needs it (and again after "Find Centre Edge" or a new scene);
//                it is not re-taken per stroke, so sculpting one side does not move the
//                plane. Object transforms (not in Cumadh yet) will replace it with the
//                object's pivot and axis here, without touching the stroke engine.
//   Tangent,     the object's topological mirror (core/mesh/topological_mirror.h):
//   Topological  found automatically ("Find Centre Edge", also done the first time a
//                stroke needs it) by trying the X, Y and Z centre planes, or seeded by a
//                picked edge ("Pick Centre Edge", then click near an edge on the centre
//                line). Failures are reported in words, and the stroke then sculpts
//                one side.
// StrokeController asks strokeSymmetry() for each stroke's settings. Base meshes are
// read under the viewport's mesh lock (a stroke may still be writing). The maps are
// handed to the stroke worker, which extends them to the stroke's level (ADR-011: it
// is their only user while a stroke runs); this controller only replaces them.

#include "sculpt/symmetry.h"

#include <QObject>
#include <QPointF>
#include <QString>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace cumadh {
class LevelMirrors;
class MultiresMesh;
} // namespace cumadh

namespace cumadh::app {

class LevelController;
class VulkanViewport;

class SymmetryController final : public QObject {
    Q_OBJECT

  public:
    // The Mirror list, in MUDBOX_PARITY §3's order.
    enum class Choice { Off, WorldX, WorldY, WorldZ, LocalX, LocalY, LocalZ, Tangent, Topological };
    static constexpr int kChoiceCount = 9;

    SymmetryController(VulkanViewport* viewport, LevelController* levels, QObject* parent);

    Choice choice() const { return m_choice; }
    void setChoice(Choice choice);
    static QString choiceName(Choice choice);
    // Tangent and Topological read the topological mirror.
    static bool needsTopology(Choice choice) {
        return choice == Choice::Tangent || choice == Choice::Topological;
    }

    // "Find Centre Edge": the target object's topological mirror, found automatically.
    // True if found (the status says so either way).
    bool findCentreEdge();
    // "Pick Centre Edge": the next click in the viewport picks the edge (Esc cancels).
    void armPick();
    // The click: seeds the mirror with the base edge nearest the surface point under
    // `pixel`. Consumes the click (true) while armed.
    bool pickAt(QPointF pixel);

    // The symmetry for a stroke on scene object `object`.
    sculpt::StrokeSymmetry strokeSymmetry(std::size_t object, const MultiresMesh& mesh);

    // A short line for the Sculpt Tools panel (the mirror in use and, for the
    // topological modes, what was found) and the same in a full sentence, with what to
    // do next (the panel's tooltip and the status bar).
    const QString& status() const { return m_status; }
    const QString& details() const { return m_details; }
    // What the status bar says after a stroke that asked for a mirror the object cannot give
    // (StrokeStats::symmetryProblem), naming the mode chosen (QA 2026-10: Tangent was told of
    // a missing topological mirror).
    QString unmirroredStrokeMessage() const;

  signals:
    void choiceChanged(Choice choice);
    void statusChanged();
    void message(const QString& text);

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

  private:
    struct ObjectState {
        std::shared_ptr<LevelMirrors> topology;
        std::optional<Vec3> localCentre;
    };
    ObjectState& state(std::size_t object);
    // Detects the mirror of `mesh`'s base (caller holds the mesh lock).
    bool detect(ObjectState& state, const MultiresMesh& mesh);
    void setStatus(QString status, QString details);
    void describe();

    VulkanViewport* m_viewport;
    LevelController* m_levels;
    Choice m_choice = Choice::Off;
    std::vector<ObjectState> m_objects; // per scene object; reset with the scene
    bool m_pickArmed = false;
    QString m_status;
    QString m_details;
};

} // namespace cumadh::app
