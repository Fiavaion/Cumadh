#include "remesh/remesh_command.h"

#include <utility>

namespace cumadh::remesh {

RemeshCommand::RemeshCommand(MultiresMesh& mesh, MultiresMesh remeshed)
    : m_mesh(&mesh), m_held(std::move(remeshed)) {}

const std::string& RemeshCommand::label() const {
    static const std::string text = "Remesh";
    return text;
}

void RemeshCommand::swapMeshes() {
    MultiresMesh shown = std::move(*m_mesh);
    *m_mesh = std::move(m_held);
    m_held = std::move(shown);
}

bool RemeshCommand::redo() {
    swapMeshes();
    m_applied = true;
    return true;
}

void RemeshCommand::undo() {
    swapMeshes();
    m_applied = false;
}

std::size_t RemeshCommand::byteSize() const {
    return sizeof(RemeshCommand) + static_cast<std::size_t>(m_held.allocatedBytes() + m_held.indexBytes());
}

void RemeshCommand::collectChanges(std::vector<MeshChange>& out) const {
    out.push_back(MeshChange{m_mesh, m_mesh->activeLevel(), {}, true});
}

} // namespace cumadh::remesh
