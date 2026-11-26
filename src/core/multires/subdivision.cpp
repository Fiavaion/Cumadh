#include "core/multires/subdivision.h"

#include "core/mesh/freeze_mask.h"

#include <opensubdiv/far/primvarRefiner.h>
#include <opensubdiv/far/topologyDescriptor.h>
#include <opensubdiv/far/topologyRefiner.h>
#include <opensubdiv/far/topologyRefinerFactory.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <vector>

namespace cumadh {
namespace {

namespace Far = OpenSubdiv::Far;
namespace Sdc = OpenSubdiv::Sdc;

constexpr uint64_t kMaxIndex = std::numeric_limits<uint32_t>::max();
constexpr uint64_t kMaxOsdIndex = std::numeric_limits<int>::max(); // Far::Index is int

// PrimvarRefiner reads `src[i]` and writes `dst[i]` through objects with Clear() and
// AddWithWeight(value, weight). These views give it that interface straight over our
// arrays of Vec2 or Vec3, so nothing is copied into OpenSubdiv's own vertex types.
template <typename V>
struct ConstPrimvar {
    const V& value;
};

template <typename V>
struct Primvar {
    V& value;
    void Clear() { value = V{}; }
    void AddWithWeight(const ConstPrimvar<V>& source, float weight) { value = value + source.value * weight; }
    void AddWithWeight(const Primvar<V>& source, float weight) { value = value + source.value * weight; }
};

template <typename V>
struct ConstPrimvarArray {
    const V* data;
    ConstPrimvar<V> operator[](Far::Index i) const { return {data[i]}; }
};

template <typename V>
struct PrimvarArray {
    V* data;
    Primvar<V> operator[](Far::Index i) const { return {data[i]}; }
};

// Why `mesh` cannot be refined, or empty.
std::string checkRefinable(const Mesh& mesh) {
    if (!cornersInRange(mesh)) {
        return "the mesh's faces refer to corners or vertices it does not have";
    }
    if (mesh.vertexCount() > kMaxOsdIndex || mesh.corners.size() > kMaxOsdIndex) {
        return "the mesh is too large to subdivide";
    }
    // The level above has one quad (four corners) per corner of this one.
    if (4 * static_cast<uint64_t>(mesh.corners.size()) > kMaxIndex) {
        return "the next level would have too many faces for 32-bit indices";
    }
    uint32_t expectedFirst = 0;
    for (const Face& face : mesh.faces) {
        if (face.cornerCount < 3) {
            return "the mesh has faces with fewer than three corners";
        }
        if (face.firstCorner != expectedFirst) {
            return "the mesh's face corners are not stored in face order";
        }
        expectedFirst += face.cornerCount;
    }
    return {};
}

// Per-corner UVs -> OpenSubdiv's face-varying form: a list of values and, per corner,
// the value it uses. Corners of one vertex that have exactly the same UV share a value;
// a vertex on a UV seam gets one value per side. Deterministic: vertices in order, and
// each vertex's corners in corner order.
struct FaceVaryingUvs {
    std::vector<Vec2> values;
    std::vector<Far::Index> valueOfCorner;
};

FaceVaryingUvs weldUvs(const Mesh& mesh, std::span<const Vec2> cornerUvs) {
    // vertex -> corners, as compressed rows.
    std::vector<uint32_t> starts(mesh.positions.size() + 1, 0);
    for (const uint32_t vertex : mesh.corners) {
        ++starts[vertex + 1];
    }
    for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
        starts[v + 1] += starts[v];
    }
    std::vector<uint32_t> cornersOfVertex(mesh.corners.size());
    {
        std::vector<uint32_t> fill(starts.begin(), starts.end() - 1);
        for (uint32_t corner = 0; corner < mesh.corners.size(); ++corner) {
            cornersOfVertex[fill[mesh.corners[corner]]++] = corner;
        }
    }

    FaceVaryingUvs result;
    result.valueOfCorner.resize(mesh.corners.size());
    result.values.reserve(mesh.positions.size());
    for (std::size_t v = 0; v < mesh.positions.size(); ++v) {
        const std::size_t firstValue = result.values.size();
        for (uint32_t i = starts[v]; i < starts[v + 1]; ++i) {
            const uint32_t corner = cornersOfVertex[i];
            const Vec2 uv = cornerUvs[corner];
            std::size_t value = firstValue;
            while (value < result.values.size() && !(result.values[value] == uv)) {
                ++value;
            }
            if (value == result.values.size()) {
                result.values.push_back(uv);
            }
            result.valueOfCorner[corner] = static_cast<Far::Index>(value);
        }
    }
    return result;
}

Sdc::Options subdivisionRules() {
    Sdc::Options options;
    options.SetVtxBoundaryInterpolation(Sdc::Options::VTX_BOUNDARY_EDGE_AND_CORNER);
    options.SetFVarLinearInterpolation(Sdc::Options::FVAR_LINEAR_CORNERS_ONLY);
    return options;
}

// A refiner over `mesh`'s topology, refined once. Null if OpenSubdiv refuses the
// topology. `uvs`, if given, becomes face-varying channel 0.
std::unique_ptr<Far::TopologyRefiner> refineOnce(const Mesh& mesh, const FaceVaryingUvs* uvs) {
    std::vector<int> faceSizes(mesh.faces.size());
    for (std::size_t f = 0; f < mesh.faces.size(); ++f) {
        faceSizes[f] = static_cast<int>(mesh.faces[f].cornerCount);
    }
    Far::TopologyDescriptor descriptor;
    descriptor.numVertices = static_cast<int>(mesh.positions.size());
    descriptor.numFaces = static_cast<int>(mesh.faces.size());
    descriptor.numVertsPerFace = faceSizes.data();
    // uint32_t and int may alias; checkRefinable() keeps every index below 2^31.
    descriptor.vertIndicesPerFace = reinterpret_cast<const Far::Index*>(mesh.corners.data());
    Far::TopologyDescriptor::FVarChannel channel;
    if (uvs != nullptr) {
        channel.numValues = static_cast<int>(uvs->values.size());
        channel.valueIndices = uvs->valueOfCorner.data();
        descriptor.numFVarChannels = 1;
        descriptor.fvarChannels = &channel;
    }

    using Factory = Far::TopologyRefinerFactory<Far::TopologyDescriptor>;
    std::unique_ptr<Far::TopologyRefiner> refiner(
        Factory::Create(descriptor, Factory::Options(Sdc::SCHEME_CATMARK, subdivisionRules())));
    if (!refiner) {
        return nullptr;
    }
    Far::TopologyRefiner::UniformOptions uniform(1);
    uniform.fullTopologyInLastLevel = false; // the new level needs only its face lists
    refiner->RefineUniform(uniform);
    return refiner;
}

// The freeze mask of the new level (ADR-014): carried up with OpenSubdiv's *varying*
// (linear) weights, not Catmull-Clark's: a vertex's child keeps the vertex's value, an
// edge's child takes the mean of its two ends and a face's child the mean of its
// corners. The mask stays in [0, 1], a vertex frozen below keeps its child frozen, and
// the border of a frozen region becomes a one-vertex ramp. A child whose parents are
// all fully frozen (or all free) must come out exactly 1 (or 0): the means of 2 and 4
// ones are exact, an n-gon's sum of n weights of 1/n can be an ulp off, so values are
// snapped (snapFreeze; a value within its thousandth of 1 or 0 only comes from such
// parents or from parents that were themselves that close).
void propagateFreeze(const Far::PrimvarRefiner& primvars, const std::vector<float>& coarse,
                     std::vector<float>& fine, std::size_t fineCount) {
    fine.assign(fineCount, 0.0f);
    PrimvarArray<float> fineValues{fine.data()};
    primvars.InterpolateVarying(1, ConstPrimvarArray<float>{coarse.data()}, fineValues);
    for (float& value : fine) {
        value = snapFreeze(value);
    }
}

// The new level's UVs, one per corner in its face order: `uvs` (face-varying channel 0
// of `refiner`) interpolated by the face-varying rules (FVAR_LINEAR_CORNERS_ONLY).
std::vector<Vec2> fineCornerUvs(const Far::TopologyRefiner& refiner, const Far::PrimvarRefiner& primvars,
                                const FaceVaryingUvs& uvs) {
    const Far::TopologyLevel& fine = refiner.GetLevel(1);
    std::vector<Vec2> fineValues(static_cast<std::size_t>(fine.GetNumFVarValues(0)));
    PrimvarArray<Vec2> fineUvs{fineValues.data()};
    primvars.InterpolateFaceVarying(1, ConstPrimvarArray<Vec2>{uvs.values.data()}, fineUvs, 0);
    std::vector<Vec2> corners;
    corners.reserve(static_cast<std::size_t>(fine.GetNumFaceVertices()));
    for (int f = 0; f < fine.GetNumFaces(); ++f) {
        const Far::ConstIndexArray values = fine.GetFaceFVarValues(static_cast<Far::Index>(f), 0);
        for (int i = 0; i < values.size(); ++i) {
            corners.push_back(fineValues[static_cast<std::size_t>(values[i])]);
        }
    }
    return corners;
}

} // namespace

bool cornersInRange(const Mesh& mesh) {
    for (const Face& face : mesh.faces) {
        if (uint64_t{face.firstCorner} + face.cornerCount > mesh.corners.size()) {
            return false;
        }
    }
    for (const uint32_t vertex : mesh.corners) {
        if (vertex >= mesh.positions.size()) {
            return false;
        }
    }
    return true;
}

SubdivisionResult subdivide(const Mesh& coarse, std::span<const Vec3> positions) {
    SubdivisionResult result;
    if (positions.size() != coarse.positions.size()) {
        result.error = "the positions do not match the mesh";
        return result;
    }
    if (result.error = checkRefinable(coarse); !result.error.empty()) {
        return result;
    }
    const bool withUvs = !coarse.uvs.empty();
    FaceVaryingUvs uvs;
    if (withUvs) {
        uvs = weldUvs(coarse, coarse.uvs);
    }
    std::unique_ptr<Far::TopologyRefiner> refiner = refineOnce(coarse, withUvs ? &uvs : nullptr);
    if (!refiner) {
        result.error = "OpenSubdiv cannot subdivide this mesh's topology";
        return result;
    }

    result.coarseEdges = static_cast<uint64_t>(refiner->GetLevel(0).GetNumEdges());
    // Topology of the new level: every face is a quad.
    const Far::TopologyLevel& fine = refiner->GetLevel(1);
    Mesh& mesh = result.mesh;
    const auto faceCount = static_cast<std::size_t>(fine.GetNumFaces());
    mesh.faces.resize(faceCount);
    mesh.corners.resize(faceCount * 4);
    uint32_t corner = 0;
    for (std::size_t f = 0; f < faceCount; ++f) {
        const Far::ConstIndexArray verts = fine.GetFaceVertices(static_cast<Far::Index>(f));
        mesh.faces[f] = Face{corner, static_cast<uint32_t>(verts.size())};
        for (int i = 0; i < verts.size(); ++i) {
            mesh.corners[corner++] = static_cast<uint32_t>(verts[i]);
        }
    }
    mesh.corners.resize(corner); // exact even if OpenSubdiv ever returned a non-quad

    const Far::PrimvarRefiner primvars(*refiner);
    mesh.positions.resize(static_cast<std::size_t>(fine.GetNumVertices()));
    PrimvarArray<Vec3> finePositions{mesh.positions.data()};
    primvars.Interpolate(1, ConstPrimvarArray<Vec3>{positions.data()}, finePositions);

    if (!coarse.freeze.empty() && coarse.freeze.size() == coarse.positions.size()) {
        propagateFreeze(primvars, coarse.freeze, mesh.freeze, mesh.positions.size());
    }

    if (withUvs) {
        mesh.uvs = fineCornerUvs(*refiner, primvars, uvs);
    }
    return result;
}

bool subdivideUvs(const Mesh& coarse, std::span<const Vec2> coarseUvs, std::vector<Vec2>& fineUvs,
                  std::string& error) {
    fineUvs.clear();
    if (coarseUvs.empty()) {
        return true;
    }
    if (coarseUvs.size() != coarse.corners.size()) {
        error = "the UVs do not match the mesh's corners";
        return false;
    }
    if (error = checkRefinable(coarse); !error.empty()) {
        return false;
    }
    const FaceVaryingUvs uvs = weldUvs(coarse, coarseUvs);
    const std::unique_ptr<Far::TopologyRefiner> refiner = refineOnce(coarse, &uvs);
    if (!refiner) {
        error = "OpenSubdiv cannot subdivide this mesh's topology";
        return false;
    }
    const Far::PrimvarRefiner primvars(*refiner);
    fineUvs = fineCornerUvs(*refiner, primvars, uvs);
    return true;
}

bool smoothInto(const Mesh& coarse, std::span<const Vec3> positions, std::span<Vec3> fine,
                std::string& error) {
    if (positions.size() != coarse.positions.size()) {
        error = "the positions do not match the mesh";
        return false;
    }
    if (error = checkRefinable(coarse); !error.empty()) {
        return false;
    }
    std::unique_ptr<Far::TopologyRefiner> refiner = refineOnce(coarse, nullptr);
    if (!refiner) {
        error = "OpenSubdiv cannot subdivide this mesh's topology";
        return false;
    }
    if (static_cast<std::size_t>(refiner->GetLevel(1).GetNumVertices()) != fine.size()) {
        error = "the level above does not belong to this mesh";
        return false;
    }
    PrimvarArray<Vec3> finePositions{fine.data()};
    Far::PrimvarRefiner(*refiner).Interpolate(1, ConstPrimvarArray<Vec3>{positions.data()}, finePositions);
    return true;
}

} // namespace cumadh
