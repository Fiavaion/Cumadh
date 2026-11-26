#pragma once

// A remesh as one undoable step (ADR-010, ADR-024; ARCHITECTURE §2.5: "Topology-changing
// ops (subdivide, remesh) store full snapshots"). The command holds the multires mesh that
// is not shown: the remeshed one before it is applied and while it is undone, the old one
// while it is applied. Applying and undoing swap them, whole (moves: every level, offset,
// layer, mask, BVH and staleness mark comes back bit for bit, and nothing is copied). The
// mesh it holds counts in byteSize(), so ADR-010's history cap sees it: a remesh of a mesh
// larger than the cap is kept as the newest entry and the older ones are trimmed.
//
// `attachment` holds what the app takes off the object with the remesh and puts back on
// undo (its paint, which needs the old mesh's UVs; app/remesh_controller.h); the command
// only keeps it alive.

#include "core/multires/multires_mesh.h"
#include "core/undo/command.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace cumadh::remesh {

class RemeshCommand final : public Command {
  public:
    RemeshCommand(MultiresMesh& mesh, MultiresMesh remeshed);

    const std::string& label() const override; // "Remesh"
    bool redo() override;
    void undo() override;
    std::size_t byteSize() const override;
    void collectChanges(std::vector<MeshChange>& out) const override;

    // The object's mesh the command swaps into.
    const MultiresMesh* mesh() const { return m_mesh; }
    // True while the remeshed mesh is the object's.
    bool applied() const { return m_applied; }
    const MultiresMesh& held() const { return m_held; }
    std::shared_ptr<void>& attachment() { return m_attachment; }

  private:
    void swapMeshes();

    MultiresMesh* m_mesh;
    MultiresMesh m_held;
    bool m_applied = false;
    std::shared_ptr<void> m_attachment;
};

} // namespace cumadh::remesh
