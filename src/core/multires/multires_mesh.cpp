#include "core/multires/multires_mesh.h"

#include "core/bvh/base_bvh.h"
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

// A copy that owns its own mesh and BVH.
MultiresLevel deepCopy(const MultiresLevel& level) {
    MultiresLevel copy = level;
    copy.mesh = std::make_shared<Mesh>(*level.mesh);
    if (level.bvh) {
        copy.bvh = std::make_shared<LevelBvh>(*level.bvh);
    }
    return copy;
}

// Frees a vector's memory, not just its elements.
template <typename T>
void release(std::vector<T>& values) {
    std::vector<T>().swap(values);
}

// The BVH order of `base`, or null if its faces refer to corners or vertices it does
// not have.
std::shared_ptr<const BaseBvh> makeBaseBvh(const Mesh& base) {
    return cornersInRange(base) ? std::make_shared<const BaseBvh>(base) : nullptr;
}

} // namespace

MultiresMesh::MultiresMesh() : MultiresMesh(Mesh{}) {}

MultiresMesh::MultiresMesh(Mesh base) {
    m_levels.push_back(baseLevel(std::move(base)));
    ensureBvh(0);
}

MultiresMesh::MultiresMesh(const MultiresMesh& other)
    : m_active(other.m_active), m_currentThrough(other.m_currentThrough), m_baseBvh(other.m_baseBvh) {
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

MultiresMesh::MultiresMesh(MultiresMesh&& other) noexcept { *this = std::move(other); }

MultiresMesh& MultiresMesh::operator=(MultiresMesh&& other) noexcept {
    if (this != &other) {
        m_levels = std::move(other.m_levels);
        m_active = other.m_active;
        m_currentThrough = other.m_currentThrough;
        m_baseBvh = std::move(other.m_baseBvh);
        // The moved-from mesh is one empty base level, without a BVH.
        other.m_levels.assign(1, MultiresLevel{std::make_shared<Mesh>(), {}, {}, {}, std::nullopt, nullptr});
        other.m_active = 0;
        other.m_currentThrough = 0;
        other.m_baseBvh.reset();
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

MemoryEstimate MultiresMesh::estimateNextLevel() const {
    MemoryEstimate estimate = cre::estimateNextLevel(counts(highestLevel()));
    // The BVH keeps, per base face, its face run (8 bytes) and its leaf (4).
    estimate.bvhBytes += uint64_t{base().faceCount()} * (sizeof(FaceRun) + sizeof(uint32_t));
    return estimate;
}

uint64_t MultiresMesh::allocatedBytes() const {
    uint64_t bytes = 0;
    for (const MultiresLevel& level : m_levels) {
        bytes += meshBytes(*level.mesh) + capacityBytes(level.smoothed) + capacityBytes(level.frames) +
                 capacityBytes(level.detail);
    }
    return bytes;
}

uint64_t MultiresMesh::indexBytes() const {
    uint64_t bytes = m_baseBvh ? m_baseBvh->allocatedBytes() : 0;
    for (const MultiresLevel& level : m_levels) {
        bytes += level.bvh ? level.bvh->allocatedBytes() : 0;
    }
    return bytes;
}

bool MultiresMesh::fitsBudget(const MemoryBudget& budget, MemoryEstimate* estimate) const {
    const MemoryEstimate next = estimateNextLevel();
    if (estimate != nullptr) {
        *estimate = next;
    }
    const uint64_t peakCpu =
        allocatedBytes() + indexBytes() + next.cpuBytes + next.bvhBytes + next.transientBytes;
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
    if (m_currentThrough > top) {
        m_currentThrough = top;
    }
    if (m_active > top) {
        m_active = top;
        ensureBvh(top);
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
    // A new base means a new BVH order (and new face runs above it), built when the
    // base is next prepared or shown: on a dense level that takes seconds, which the
    // caller can spend on a worker (prepareLevel).
    m_baseBvh.reset();
    for (MultiresLevel& level : m_levels) {
        level.bvh.reset();
    }
    return true;
}

bool MultiresMesh::setActiveLevel(std::size_t index, std::string* error) {
    if (index >= m_levels.size() || !updateThrough(index, error)) {
        return false;
    }
    ensureBvh(index);
    for (std::size_t k = 0; k < m_levels.size(); ++k) {
        if (k != index) {
            m_levels[k].bvh.reset();
        }
    }
    m_active = index;
    return true;
}

bool MultiresMesh::prepareLevel(std::size_t index, std::string* error) {
    if (index >= m_levels.size() || !updateThrough(index, error)) {
        return false;
    }
    ensureBvh(index);
    return true;
}

void MultiresMesh::ensureBvh(std::size_t index) {
    if (!m_baseBvh) {
        m_baseBvh = makeBaseBvh(base());
    }
    MultiresLevel& level = m_levels[index];
    if (!level.bvh && m_baseBvh) {
        level.bvh = LevelBvh::build(m_baseBvh, base(), *level.mesh, index);
    }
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
    // Only the active level can have a BVH here (the edit was below it): refit it, and
    // everything it shows needs uploading again.
    if (level.bvh) {
        level.bvh->refitAll(*level.mesh);
        for (uint32_t leaf = 0; leaf < level.bvh->leaves().size(); ++leaf) {
            level.bvh->markDirty(leaf);
        }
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
    if (level.bvh) {
        level.bvh->verticesMoved(*level.mesh, vertices);
    }
    m_currentThrough = index;
    return true;
}

std::optional<RayHit> MultiresMesh::raycast(const Ray& ray) const {
    const LevelBvh* bvh = levelBvh(m_active);
    return bvh != nullptr ? bvh->raycast(active(), ray) : std::nullopt;
}

void MultiresMesh::gather(Vec3 centre, float radius, std::vector<GatherHit>& hits) const {
    if (const LevelBvh* bvh = levelBvh(m_active)) {
        bvh->gather(active(), centre, radius, hits);
    }
}

} // namespace cre
