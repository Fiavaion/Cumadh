#include "core/multires/multires_mesh.h"

#include "core/bvh/base_bvh.h"
#include "core/mesh/edges.h"
#include "core/multires/partial_resmooth.h"
#include "core/multires/subdivision.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <utility>

namespace cumadh {
namespace {

template <typename T>
uint64_t capacityBytes(const std::vector<T>& values) {
    return static_cast<uint64_t>(values.capacity()) * sizeof(T);
}

uint64_t meshBytes(const Mesh& mesh) {
    const Adjacency& adjacency = mesh.adjacency;
    return capacityBytes(mesh.positions) + capacityBytes(mesh.faces) + capacityBytes(mesh.corners) +
           capacityBytes(mesh.uvs) + capacityBytes(mesh.freeze) +
           capacityBytes(adjacency.vertexFaces.starts) + capacityBytes(adjacency.vertexFaces.values) +
           capacityBytes(adjacency.vertexVertices.starts) + capacityBytes(adjacency.vertexVertices.values) +
           capacityBytes(adjacency.edges) + capacityBytes(adjacency.edgeFaces.starts) +
           capacityBytes(adjacency.edgeFaces.values);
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

// A UV generation no mesh of this process has had (uvGeneration()). One counter for every
// mesh, not one per mesh: a remesh swaps a whole new MultiresMesh in, whose own count
// would start again where the old mesh's had been, and a cache keyed on it would take the
// new mesh's UVs for the old's.
uint64_t nextUvGeneration() {
    static std::atomic<uint64_t> counter{0};
    return counter.fetch_add(1, std::memory_order_relaxed) + 1;
}

} // namespace

MultiresMesh::MultiresMesh() : MultiresMesh(Mesh{}) {}

MultiresMesh::MultiresMesh(Mesh base) : m_uvGeneration(nextUvGeneration()) {
    m_levels.push_back(baseLevel(std::move(base)));
    ensureBvh(0);
}

MultiresMesh::MultiresMesh(const MultiresMesh& other)
    : m_active(other.m_active), m_currentThrough(other.m_currentThrough), m_baseBvh(other.m_baseBvh),
      m_baseVertexFaces(other.m_baseVertexFaces), m_edits(other.m_edits),
      m_editsUnknown(other.m_editsUnknown), m_partialResmoothing(other.m_partialResmoothing),
      m_resmoothStats(other.m_resmoothStats), m_uvGeneration(nextUvGeneration()) {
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
        m_baseVertexFaces = std::move(other.m_baseVertexFaces);
        m_edits = std::move(other.m_edits);
        m_editsUnknown = other.m_editsUnknown;
        m_partialResmoothing = other.m_partialResmoothing;
        m_resmoothStats = other.m_resmoothStats;
        m_uvGeneration = other.m_uvGeneration;
        // The moved-from mesh is one empty base level, without a BVH.
        other.m_levels.assign(1,
                              MultiresLevel{std::make_shared<Mesh>(), {}, {}, {}, std::nullopt, nullptr, {}});
        other.m_active = 0;
        other.m_currentThrough = 0;
        other.m_baseBvh.reset();
        other.m_baseVertexFaces.reset();
        other.m_edits.clear();
        other.m_editsUnknown = false;
        other.m_uvGeneration = nextUvGeneration(); // its UVs are gone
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
    MemoryEstimate estimate = cumadh::estimateNextLevel(counts(highestLevel()));
    // The BVH keeps, per cell (a base face, or part of one on a dense level), its face
    // run (8 bytes), its base face's rank (4) and its leaf (4).
    estimate.bvhBytes +=
        LevelBvh::cellCount(base(), m_levels.size()) * (sizeof(FaceRun) + 2 * sizeof(uint32_t));
    return estimate;
}

uint64_t MultiresMesh::allocatedBytes() const {
    uint64_t bytes = 0;
    for (const MultiresLevel& level : m_levels) {
        bytes += meshBytes(*level.mesh) + capacityBytes(level.smoothed) + capacityBytes(level.frames) +
                 capacityBytes(level.detail) + level.layers.byteSize();
    }
    return bytes;
}

uint64_t MultiresMesh::indexBytes() const {
    uint64_t bytes = m_baseBvh ? m_baseBvh->allocatedBytes() : 0;
    for (const MultiresLevel& level : m_levels) {
        bytes += level.bvh ? level.bvh->allocatedBytes() : 0;
    }
    if (m_baseVertexFaces) {
        bytes += capacityBytes(m_baseVertexFaces->starts) + capacityBytes(m_baseVertexFaces->values);
    }
    return bytes;
}

bool MultiresMesh::fitsBudget(const MemoryBudget& budget, MemoryEstimate* estimate,
                              uint64_t heldElsewhere) const {
    const MemoryEstimate next = estimateNextLevel();
    if (estimate != nullptr) {
        *estimate = next;
    }
    const uint64_t peakCpu =
        heldElsewhere + allocatedBytes() + indexBytes() + next.cpuBytes + next.bvhBytes + next.transientBytes;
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

LevelBuild MultiresMesh::buildNextLevel(bool withBvh) const {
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
    if (withBvh && m_baseBvh) {
        level.bvh = LevelBvh::build(m_baseBvh, base(), *level.mesh, top + 1);
    }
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
    forgetEditsIfCurrent();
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
    base.layers = LayerStack{}; // the base has no layers; the visible ones live on in its finals
    m_active = 0;
    m_currentThrough -= removed; // the active level was current, so this stays >= 0
    // A new base means a new BVH order (and new face runs above it), built when the
    // base is next prepared or shown: on a dense level that takes seconds, which the
    // caller can spend on a worker (prepareLevel). Recorded edits named the old base's
    // faces: stale levels, if any, re-smooth in full.
    m_baseBvh.reset();
    m_baseVertexFaces.reset();
    m_editsUnknown = m_currentThrough < highestLevel();
    m_edits.clear();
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
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    if (!m_baseBvh) {
        m_baseBvh = makeBaseBvh(base());
    }
    const auto ordered = Clock::now();
    MultiresLevel& level = m_levels[index];
    if (!level.bvh && m_baseBvh) {
        level.bvh = LevelBvh::build(m_baseBvh, base(), *level.mesh, index);
        const auto seconds = [](Clock::duration d) { return std::chrono::duration<double>(d).count(); };
        const double total = seconds(Clock::now() - start);
        spdlog::log(total >= 0.25 ? spdlog::level::info : spdlog::level::debug,
                    "BVH of level {} ({} faces): {} leaves in {:.2f} s, of which {:.2f} s ordering the base",
                    index, level.mesh->faceCount(), level.bvh ? level.bvh->leaves().size() : 0, total,
                    seconds(ordered - start));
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
    forgetEditsIfCurrent();
    return true;
}

void MultiresMesh::forgetEditsIfCurrent() {
    if (m_currentThrough == highestLevel()) {
        m_edits.clear();
        m_editsUnknown = false;
    }
}

std::vector<uint8_t> MultiresMesh::staleRegion(std::size_t index) {
    std::vector<uint8_t> region;
    for (std::size_t edited = 0; edited < index && edited < m_edits.size(); ++edited) {
        if (m_edits[edited].empty()) {
            continue;
        }
        if (!m_baseVertexFaces) {
            m_baseVertexFaces = baseVertexFaces(base());
        }
        std::vector<uint8_t> reach = m_edits[edited];
        growRegion(base(), *m_baseVertexFaces, reach, resmoothReach(edited, index));
        if (region.empty()) {
            region = std::move(reach);
        } else {
            for (std::size_t f = 0; f < region.size(); ++f) {
                region[f] |= reach[f];
            }
        }
    }
    return region;
}

void MultiresMesh::rebuildLevel(std::size_t index, std::string& error) {
    const Mesh& below = *m_levels[index - 1].mesh;
    MultiresLevel& level = m_levels[index];
    bool done = false;
    bool unchanged = false; // nothing below this level moved: its arrays stand
    if (m_partialResmoothing && !m_editsUnknown && m_baseBvh) {
        const std::vector<uint8_t> region = staleRegion(index);
        const auto flagged = static_cast<uint64_t>(std::count(region.begin(), region.end(), uint8_t{1}));
        if (region.empty() || flagged == 0) {
            done = true; // nothing below this level moved
            unchanged = true;
        } else if (2 * flagged <= region.size()) {
            uint64_t recomputed = 0;
            const LevelArrays arrays{*level.mesh,  level.smoothed,        level.frames,
                                     level.detail, level.mesh->positions, level.layers};
            done = resmoothRegion(base(), *m_baseVertexFaces, index, below, region, arrays, &recomputed);
            if (done) {
                ++m_resmoothStats.partialLevels;
                m_resmoothStats.partialVertices += recomputed;
            }
        }
    }
    if (!done) {
        if (!smoothInto(below, below.positions, level.smoothed, error)) {
            return;
        }
        computeTangentFrames(*level.mesh, level.smoothed, level.frames);
        std::vector<Vec3>& finalPositions = level.mesh->positions;
        for (std::size_t v = 0; v < finalPositions.size(); ++v) {
            finalPositions[v] = levelFinal(level, static_cast<uint32_t>(v));
        }
        ++m_resmoothStats.fullLevels;
    }
    // Only the active level can have a BVH here (the edit was below it): refit it, and
    // everything it shows needs uploading again.
    if (level.bvh && !unchanged) {
        level.bvh->refitAll(*level.mesh);
        for (uint32_t leaf = 0; leaf < level.bvh->leaves().size(); ++leaf) {
            level.bvh->markDirty(leaf);
        }
    }
}

void MultiresMesh::flagOwners(std::size_t index, std::span<const uint32_t> vertices,
                              std::vector<uint8_t>& faces) const {
    const MultiresLevel& level = m_levels[index];
    if (level.bvh) {
        for (const uint32_t v : vertices) {
            const uint32_t owner = level.bvh->ownerFace(v);
            if (owner != LevelBvh::kNoIndex) {
                faces[owner] = 1;
            }
        }
        return;
    }
    // No BVH (a level that is not shown): find the base faces whose descendants use a
    // moved vertex by scanning them all.
    const Mesh& mesh = *level.mesh;
    std::vector<uint8_t> moved(mesh.positions.size(), 0);
    for (const uint32_t v : vertices) {
        moved[v] = 1;
    }
    const unsigned shift = index == 0 ? 0u : static_cast<unsigned>(2 * (index - 1));
    for (uint32_t f = 0; f < base().faceCount(); ++f) {
        const Face& face = base().faces[f];
        const uint32_t first = index == 0 ? f : face.firstCorner << shift;
        const uint32_t count = index == 0 ? 1 : face.cornerCount << shift;
        for (uint32_t g = first; g < first + count && faces[f] == 0; ++g) {
            for (const uint32_t v : mesh.faceVertices(g)) {
                if (moved[v] != 0) {
                    faces[f] = 1;
                    break;
                }
            }
        }
    }
}

bool MultiresMesh::setPositions(std::size_t index, std::span<const uint32_t> vertices,
                                std::span<const Vec3> positions, uint32_t layer) {
    if (index >= m_levels.size() || !isCurrent(index) || vertices.size() != positions.size()) {
        return false;
    }
    MultiresLevel& level = m_levels[index];
    if (layer != kBaseDetail &&
        (index == 0 || layerWriteRefusal(level.layers, layer) != LayerRefusal::None)) {
        return false;
    }
    std::vector<Vec3>& finalPositions = level.mesh->positions;
    for (const uint32_t vertex : vertices) {
        if (vertex >= finalPositions.size()) {
            return false;
        }
    }
    SculptLayer* target = level.layers.find(layer); // null: the base detail
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const uint32_t v = vertices[i];
        if (index == 0) {
            finalPositions[v] = positions[i];
            continue;
        }
        // The total offset the new position asks for, in the vertex's frame.
        const Vec3 wanted = level.frames[v].toLocal(positions[i] - level.smoothed[v]);
        if (target == nullptr) {
            // The base detail takes what the layers do not give. Without layers this is
            // the offset itself, bit for bit.
            Vec3 layered;
            level.detail[v] = layersOnly(level.layers, v, layered) ? wanted - layered : wanted;
        } else {
            // The layer takes the change at its opacity: the vertex lands where asked.
            const Vec3 change = wanted - layeredOffset(level.detail[v], level.layers, v);
            Vec3& offset = target->offsets.write(v);
            offset = offset + change / target->opacity;
        }
        // Above the base the stored position is what the offsets rebuild, which can
        // differ from the one asked for in the last bit: re-smoothing recomputes it the
        // same way, so a vertex an edit below does not reach keeps its exact bits.
        finalPositions[v] = levelFinal(level, v);
    }
    verticesWritten(index, vertices);
    return true;
}

bool MultiresMesh::setFreeze(std::size_t index, std::span<const uint32_t> vertices,
                             std::span<const float> values) {
    if (index >= m_levels.size() || vertices.size() != values.size()) {
        return false;
    }
    Mesh& mesh = *m_levels[index].mesh;
    for (const uint32_t vertex : vertices) {
        if (vertex >= mesh.positions.size()) {
            return false;
        }
    }
    if (mesh.freeze.size() != mesh.positions.size()) {
        mesh.freeze.assign(mesh.positions.size(), 0.0f);
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        mesh.freeze[vertices[i]] = values[i];
    }
    if (LevelBvh* bvh = m_levels[index].bvh.get()) {
        for (const uint32_t leaf : bvh->leavesOwning(vertices)) {
            bvh->markDirty(leaf);
        }
    }
    return true;
}

bool MultiresMesh::setBaseUvs(std::vector<Vec2> uvs, std::string* error) {
    const auto fail = [error](std::string text) {
        if (error != nullptr) {
            *error = std::move(text);
        }
        return false;
    };
    if (!uvs.empty() && uvs.size() != base().corners.size()) {
        return fail("the UVs do not match the base mesh's corners");
    }
    // Every level's new UVs first, so a failure changes nothing. Each level's come from
    // the level below's new ones: its topology is all subdivideUvs reads besides them.
    std::vector<std::vector<Vec2>> levelUvs(m_levels.size());
    levelUvs[0] = std::move(uvs);
    for (std::size_t k = 1; k < m_levels.size(); ++k) {
        std::string failed;
        if (!subdivideUvs(*m_levels[k - 1].mesh, levelUvs[k - 1], levelUvs[k], failed)) {
            return fail("level " + std::to_string(k) + ": " + failed);
        }
        if (!levelUvs[k].empty() && levelUvs[k].size() != m_levels[k].mesh->corners.size()) {
            return fail("level " + std::to_string(k) + " does not belong to this base");
        }
    }
    for (std::size_t k = 0; k < m_levels.size(); ++k) {
        m_levels[k].mesh->uvs = std::move(levelUvs[k]);
    }
    m_uvGeneration = nextUvGeneration();
    return true;
}

void MultiresMesh::verticesWritten(std::size_t index, std::span<const uint32_t> vertices) {
    // Levels above re-smooth where these vertices can reach (partial_resmooth.h), or
    // in full if the base has no BVH order to name its faces by yet.
    if (index < highestLevel()) {
        if (m_baseBvh) {
            m_edits.resize(m_levels.size());
            std::vector<uint8_t>& faces = m_edits[index];
            faces.resize(base().faceCount(), 0);
            flagOwners(index, vertices, faces);
        } else {
            m_editsUnknown = true;
        }
    }
    MultiresLevel& level = m_levels[index];
    if (level.bvh) {
        level.bvh->verticesMoved(*level.mesh, vertices);
    }
    m_currentThrough = index;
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

} // namespace cumadh
