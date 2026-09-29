#include "core/multires/multires_mesh.h"

#include "core/mesh/edges.h"
#include "core/multires/subdivision.h"

#include <utility>

namespace cre {
namespace {

template <typename T>
uint64_t capacityBytes(const std::vector<T>& values) {
    return static_cast<uint64_t>(values.capacity()) * sizeof(T);
}

uint64_t meshBytes(const Mesh& mesh) {
    const Adjacency& adjacency = mesh.adjacency;
    return capacityBytes(mesh.positions) + capacityBytes(mesh.faces) + capacityBytes(mesh.corners) +
           capacityBytes(mesh.uvs) + capacityBytes(adjacency.vertexFaces.starts) +
           capacityBytes(adjacency.vertexFaces.values) + capacityBytes(adjacency.vertexVertices.starts) +
           capacityBytes(adjacency.vertexVertices.values) + capacityBytes(adjacency.edges) +
           capacityBytes(adjacency.edgeFaces.starts) + capacityBytes(adjacency.edgeFaces.values);
}

MultiresLevel baseLevel(Mesh mesh) {
    MultiresLevel level;
    level.mesh = std::make_shared<Mesh>(std::move(mesh));
    return level;
}

// A copy that owns its own mesh.
MultiresLevel deepCopy(const MultiresLevel& level) {
    MultiresLevel copy = level;
    copy.mesh = std::make_shared<Mesh>(*level.mesh);
    return copy;
}

// Frees a vector's memory, not just its elements.
template <typename T>
void release(std::vector<T>& values) {
    std::vector<T>().swap(values);
}

} // namespace

MultiresMesh::MultiresMesh() : MultiresMesh(Mesh{}) {}

MultiresMesh::MultiresMesh(Mesh base) { m_levels.push_back(baseLevel(std::move(base))); }

MultiresMesh::MultiresMesh(const MultiresMesh& other)
    : m_active(other.m_active), m_currentThrough(other.m_currentThrough) {
    m_levels.reserve(other.m_levels.size());
    for (const MultiresLevel& level : other.m_levels) {
        m_levels.push_back(deepCopy(level));
    }
}

MultiresMesh& MultiresMesh::operator=(const MultiresMesh& other) {
    if (this != &other) {
        MultiresMesh copy(other);
        *this = std::move(copy);
    }
    return *this;
}

MultiresMesh::MultiresMesh(MultiresMesh&& other) noexcept
    : m_levels(std::move(other.m_levels)), m_active(other.m_active),
      m_currentThrough(other.m_currentThrough) {
    other.m_levels.assign(1, MultiresLevel{std::make_shared<Mesh>(), {}, {}, {}, std::nullopt});
    other.m_active = 0;
    other.m_currentThrough = 0;
}

MultiresMesh& MultiresMesh::operator=(MultiresMesh&& other) noexcept {
    if (this != &other) {
        m_levels = std::move(other.m_levels);
        m_active = other.m_active;
        m_currentThrough = other.m_currentThrough;
        other.m_levels.assign(1, MultiresLevel{std::make_shared<Mesh>(), {}, {}, {}, std::nullopt});
        other.m_active = 0;
        other.m_currentThrough = 0;
    }
    return *this;
}

MultiresMesh::~MultiresMesh() = default;

LevelCounts MultiresMesh::counts(std::size_t index) const {
    const MultiresLevel& level = m_levels[index];
    const Mesh& mesh = *level.mesh;
    uint64_t edges = 0;
    if (level.edgeCount) {
        edges = *level.edgeCount;
    } else if (cornersInRange(mesh)) { // a malformed mesh cannot be subdivided anyway
        edges = uniqueEdges(mesh).size();
    }
    return LevelCounts{mesh.positions.size(), edges, mesh.faces.size(), mesh.corners.size(),
                       !mesh.uvs.empty()};
}

uint64_t MultiresMesh::allocatedBytes() const {
    uint64_t bytes = 0;
    for (const MultiresLevel& level : m_levels) {
        bytes += meshBytes(*level.mesh) + capacityBytes(level.smoothed) + capacityBytes(level.frames) +
                 capacityBytes(level.detail);
    }
    return bytes;
}

bool MultiresMesh::fitsBudget(const MemoryBudget& budget, MemoryEstimate* estimate) const {
    const MemoryEstimate next = estimateNextLevel();
    if (estimate != nullptr) {
        *estimate = next;
    }
    const uint64_t peakCpu = allocatedBytes() + next.cpuBytes + next.transientBytes;
    const bool cpuFits = budget.cpuBytes == 0 || peakCpu <= budget.cpuBytes;
    const bool gpuFits = budget.gpuBytes == 0 || next.gpuBytes <= budget.gpuBytes;
    return cpuFits && gpuFits;
}

AddLevelResult MultiresMesh::addLevel(const MemoryBudget& budget) {
    AddLevelResult result;
    if (!updateThrough(highestLevel(), &result.error)) {
        return result;
    }
    if (!fitsBudget(budget, &result.estimate)) {
        result.status = AddLevelStatus::OverBudget;
        return result;
    }
    LevelBuild built = buildNextLevel();
    if (!built.level) {
        result.error = built.error;
        return result;
    }
    commitLevel(std::move(*built.level));
    setActiveLevel(highestLevel());
    result.status = AddLevelStatus::Added;
    return result;
}

LevelBuild MultiresMesh::buildNextLevel() const {
    LevelBuild build;
    const std::size_t top = highestLevel();
    if (!isCurrent(top)) {
        build.error = "the highest level must be updated before a level is added on top";
        return build;
    }
    const MultiresLevel& parent = m_levels[top];
    SubdivisionResult refined = subdivide(*parent.mesh, parent.mesh->positions);
    if (!refined.ok()) {
        build.error = refined.error;
        return build;
    }

    // A new level has no detail yet: its final positions are the smoothed ones.
    MultiresLevel level;
    // Catmull-Clark: every edge splits in two and every face corner adds one.
    level.edgeCount = 2 * refined.coarseEdges + parent.mesh->corners.size();
    level.mesh = std::make_shared<Mesh>(std::move(refined.mesh));
    const std::vector<Vec3>& positions = level.mesh->positions;
    level.smoothed = positions;
    level.frames.resize(positions.size());
    computeTangentFrames(*level.mesh, level.smoothed, level.frames);
    level.detail.assign(positions.size(), Vec3{});
    build.level = std::move(level);
    return build;
}

void MultiresMesh::commitLevel(MultiresLevel level) {
    // The level below's edges follow from the new level's: E' = 2E + C.
    MultiresLevel& below = m_levels.back();
    if (!below.edgeCount && level.edgeCount) {
        below.edgeCount = (*level.edgeCount - below.mesh->corners.size()) / 2;
    }
    m_levels.push_back(std::move(level));
}

bool MultiresMesh::deleteHighestLevel() {
    if (m_levels.size() <= 1) {
        return false;
    }
    m_levels.pop_back();
    const std::size_t top = highestLevel();
    if (m_active > top) {
        m_active = top;
    }
    if (m_currentThrough > top) {
        m_currentThrough = top;
    }
    return true;
}

bool MultiresMesh::deleteLowerLevels() {
    if (m_active == 0) {
        return false;
    }
    const std::size_t removed = m_active;
    m_levels.erase(m_levels.begin(), m_levels.begin() + static_cast<std::ptrdiff_t>(removed));
    // The new base keeps its final positions; its offsets meant nothing without the
    // levels below.
    MultiresLevel& base = m_levels.front();
    release(base.smoothed);
    release(base.frames);
    release(base.detail);
    m_active = 0;
    m_currentThrough -= removed; // the active level was current, so this stays >= 0
    return true;
}

bool MultiresMesh::setActiveLevel(std::size_t index, std::string* error) {
    if (index >= m_levels.size() || !updateThrough(index, error)) {
        return false;
    }
    m_active = index;
    return true;
}

bool MultiresMesh::updateThrough(std::size_t index, std::string* error) {
    if (index >= m_levels.size()) {
        return false;
    }
    while (m_currentThrough < index) {
        std::string message;
        rebuildLevel(m_currentThrough + 1, message);
        if (!message.empty()) {
            if (error != nullptr) {
                *error = message;
            }
            return false;
        }
        ++m_currentThrough;
    }
    return true;
}

void MultiresMesh::rebuildLevel(std::size_t index, std::string& error) {
    const Mesh& below = *m_levels[index - 1].mesh;
    MultiresLevel& level = m_levels[index];
    if (!smoothInto(below, below.positions, level.smoothed, error)) {
        return;
    }
    computeTangentFrames(*level.mesh, level.smoothed, level.frames);
    std::vector<Vec3>& finalPositions = level.mesh->positions;
    for (std::size_t v = 0; v < finalPositions.size(); ++v) {
        finalPositions[v] = level.smoothed[v] + level.frames[v].toWorld(level.detail[v]);
    }
}

bool MultiresMesh::setPositions(std::size_t index, std::span<const uint32_t> vertices,
                                std::span<const Vec3> positions) {
    if (index >= m_levels.size() || !isCurrent(index) || vertices.size() != positions.size()) {
        return false;
    }
    MultiresLevel& level = m_levels[index];
    std::vector<Vec3>& finalPositions = level.mesh->positions;
    for (const uint32_t vertex : vertices) {
        if (vertex >= finalPositions.size()) {
            return false;
        }
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const uint32_t v = vertices[i];
        finalPositions[v] = positions[i];
        if (index > 0) {
            level.detail[v] = level.frames[v].toLocal(positions[i] - level.smoothed[v]);
        }
    }
    m_currentThrough = index;
    return true;
}

} // namespace cre
