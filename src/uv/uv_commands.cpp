#include "uv/uv_commands.h"

#include "core/multires/multires_mesh.h"
#include "core/undo/freeze_commands.h"

#include <algorithm>
#include <utility>

namespace cumadh::uv {

AutoUvCommand::AutoUvCommand(MultiresMesh& mesh, std::vector<Vec2> uvs)
    : m_mesh(&mesh), m_after(std::move(uvs)) {}

bool AutoUvCommand::redo() {
    if (!m_recorded) {
        m_before = m_mesh->base().uvs;
    }
    if (!m_mesh->setBaseUvs(m_after)) {
        return false;
    }
    m_recorded = true;
    return true;
}

void AutoUvCommand::undo() { m_mesh->setBaseUvs(m_before); }

std::size_t AutoUvCommand::byteSize() const {
    return sizeof(*this) + (m_before.capacity() + m_after.capacity()) * sizeof(Vec2) + m_label.capacity();
}

void AutoUvCommand::collectChanges(std::vector<MeshChange>& out) const {
    out.push_back(MeshChange{m_mesh, m_mesh->activeLevel(), {}, true});
}

std::vector<float>& maskOf(UvControls& controls, UvMask mask) {
    return mask == UvMask::Protect   ? controls.protect
           : mask == UvMask::Attract ? controls.attract
                                     : controls.seams;
}

const std::vector<float>& maskOf(const UvControls& controls, UvMask mask) {
    return mask == UvMask::Protect   ? controls.protect
           : mask == UvMask::Attract ? controls.attract
                                     : controls.seams;
}

std::string maskLabel(UvMask mask, bool clear) {
    const char* name = mask == UvMask::Protect ? "protect" : mask == UvMask::Attract ? "attract" : "seams";
    return std::string(clear ? "Clear UV " : "Set UV ") + name;
}

UvControlsCommand::UvControlsCommand(UvControls& controls, UvMask mask, std::vector<float> after, bool clear)
    : m_controls(&controls), m_mask(mask), m_after(std::move(after)), m_label(maskLabel(mask, clear)) {}

bool UvControlsCommand::redo() {
    std::vector<float>& current = maskOf(*m_controls, m_mask);
    if (current == m_after) {
        return false;
    }
    m_before = std::move(current);
    current = m_after;
    return true;
}

void UvControlsCommand::undo() { maskOf(*m_controls, m_mask) = m_before; }

std::size_t UvControlsCommand::byteSize() const {
    return sizeof(*this) + (m_before.capacity() + m_after.capacity()) * sizeof(float) + m_label.capacity();
}

std::vector<float> maskFromFreeze(const MultiresMesh& mesh, std::size_t level) {
    if (level >= mesh.levelCount()) {
        return {};
    }
    const Mesh& shown = mesh.level(level);
    const std::size_t count = mesh.base().vertexCount();
    if (shown.freeze.size() != shown.positions.size() || shown.freeze.size() < count) {
        return {};
    }
    std::vector<float> mask(shown.freeze.begin(), shown.freeze.begin() + static_cast<std::ptrdiff_t>(count));
    if (std::all_of(mask.begin(), mask.end(), [](float v) { return v == 0.0f; })) {
        return {};
    }
    return mask;
}

std::unique_ptr<Command> loadMaskIntoFreeze(MultiresMesh& mesh, std::span<const float> mask, UvMask which) {
    const Mesh& base = mesh.base();
    std::vector<uint32_t> vertices;
    std::vector<float> before;
    std::vector<float> after;
    for (uint32_t v = 0; v < base.vertexCount(); ++v) {
        const float now = freezeAt(base, v);
        const float wanted = v < mask.size() ? mask[v] : 0.0f;
        if (now != wanted) {
            vertices.push_back(v);
            before.push_back(now);
            after.push_back(wanted);
        }
    }
    if (vertices.empty()) {
        return nullptr;
    }
    const char* name = which == UvMask::Protect ? "protect" : which == UvMask::Attract ? "attract" : "seams";
    return std::make_unique<FreezeDelta>(mesh, 0, std::move(vertices), std::move(before), std::move(after),
                                         std::string("Load UV ") + name + " into freeze");
}

} // namespace cumadh::uv
