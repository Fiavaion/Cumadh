#include "render/gpu_mesh.h"

#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/mesh/edges.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"
#include "core/mesh/tangents.h"
#include "core/mesh/triangulate.h"
#include "gpu/device.h"
#include "render/display_vertices.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <span>
#include <vector>

namespace cumadh::render {
namespace {

template <typename T>
std::span<const std::byte> bytesOf(const std::vector<T>& values) {
    return std::as_bytes(std::span<const T>(values));
}

// Creates a device-local buffer and fills it; false (and an empty buffer) on failure.
template <typename T>
bool createAndUpload(gpu::Device& device, gpu::Buffer& buffer, VkBufferUsageFlags usage,
                     const std::vector<T>& data) {
    buffer = device.createBuffer(data.size() * sizeof(T), usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                 gpu::MemoryUsage::GpuOnly);
    return buffer && device.uploadBuffer(buffer, 0, bytesOf(data));
}

// Uploads `values` (one per vertex) into a new vertex buffer in display order: in
// `order`'s slot order if given, then a copy for each extra display vertex.
template <typename T>
bool uploadVertexStream(gpu::Device& device, gpu::Buffer& buffer, const std::vector<T>& values,
                        const LevelBvh* order, const std::vector<uint32_t>& extraSource) {
    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (order == nullptr && extraSource.empty()) {
        return createAndUpload(device, buffer, usage, values);
    }
    std::vector<T> ordered(values.size() + extraSource.size());
    for (std::size_t slot = 0; slot < values.size(); ++slot) {
        ordered[slot] = values[order != nullptr ? order->slotVertex()[slot] : slot];
    }
    for (std::size_t e = 0; e < extraSource.size(); ++e) {
        ordered[values.size() + e] = ordered[extraSource[e]];
    }
    return createAndUpload(device, buffer, usage, ordered);
}

// Unit tangents with their handedness as 4 x snorm16 (VK_FORMAT_R16G16B16A16_SNORM).
std::vector<int16_t> packTangents(const std::vector<Vec4>& tangents) {
    const auto snorm = [](float v) {
        return static_cast<int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
    };
    std::vector<int16_t> packed;
    packed.reserve(tangents.size() * 4);
    for (const Vec4& t : tangents) {
        packed.insert(packed.end(), {snorm(t.x), snorm(t.y), snorm(t.z), snorm(t.w)});
    }
    return packed;
}

} // namespace

bool GpuMesh::upload(gpu::Device& device, const Mesh& mesh, const LevelBvh* order, std::string& error) {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();

    const uint64_t triangleTotal = triangleCount(mesh);
    if (triangleTotal * 3 > std::numeric_limits<uint32_t>::max()) {
        error = "the mesh has too many triangles to display";
        return false;
    }
    if (order != nullptr && order->vertexCount() != mesh.vertexCount()) {
        error = "the vertex order does not belong to the mesh";
        return false;
    }

    // Each stream is uploaded and freed in turn; the normals and the display vertices
    // (which the tangents need) are kept only until their own streams are up.
    bounds = boundsOf(mesh.positions);
    vertexCount = mesh.vertexCount();
    orderId = order != nullptr ? order->orderId() : 0;
    const auto slot = [order](uint32_t vertex) { return order != nullptr ? order->slotOf(vertex) : vertex; };
    const VkBufferUsageFlags indexUsage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    const VkBufferUsageFlags vertexUsage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    std::vector<Vec3> vertexNormals = computeVertexNormals(mesh);
    DisplayVertices display;
    if (!mesh.uvs.empty()) {
        // No generator registered: no tangents (normal maps show unperturbed).
        const std::shared_ptr<const TangentGenerator> generator = tangentGenerator();
        const std::vector<Vec4> cornerTangents =
            generator ? generator->cornerTangents(mesh, vertexNormals) : std::vector<Vec4>{};
        display = buildDisplayVertices(mesh, order, cornerTangents);
    } else {
        display = buildDisplayVertices(mesh, order, {});
    }
    extraSource = std::move(display.extraSource);
    bool ok = uploadVertexStream(device, positions, mesh.positions, order, extraSource);
    if (ok) {
        ok = uploadVertexStream(device, normals, vertexNormals, order, extraSource);
    }
    vertexNormals = {};
    if (ok) { // a level without a mask shows none (all zero)
        ok = mesh.freeze.size() == mesh.positions.size()
                 ? uploadVertexStream(device, freeze, mesh.freeze, order, extraSource)
                 : uploadVertexStream(device, freeze, std::vector<float>(mesh.positions.size(), 0.0f), order,
                                      extraSource);
    }
    if (ok && !display.uvs.empty()) {
        ok = createAndUpload(device, uvs, vertexUsage, display.uvs) &&
             createAndUpload(device, tangents, vertexUsage, packTangents(display.tangents));
    }
    if (ok) {
        triangleIndexCount = static_cast<uint32_t>(display.triangles.size());
        ok = createAndUpload(device, triangles, indexUsage, display.triangles);
    }
    display = {};
    if (ok) {
        std::vector<Edge> edgeList = uniqueEdges(mesh);
        for (Edge& edge : edgeList) {
            edge = {slot(edge.v0), slot(edge.v1)};
        }
        edgeIndexCount = static_cast<uint32_t>(edgeList.size() * 2);
        ok = createAndUpload(device, edges, indexUsage, edgeList);
    }
    if (!ok) {
        error = "not enough GPU memory to display the mesh";
        *this = GpuMesh{};
        return false;
    }

    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    const double megabytes =
        static_cast<double>(positions.size() + normals.size() + freeze.size() + uvs.size() + tangents.size() +
                            triangles.size() + edges.size()) /
        (1024.0 * 1024.0);
    spdlog::info(
        "Uploaded mesh: {} vertices ({} more on UV seams), {} triangles, {} edges, {:.1f} MiB of GPU "
        "buffers, in {:.2f} s",
        vertexCount, extraSource.size(), triangleIndexCount / 3, edgeIndexCount / 2, megabytes, seconds);
    return true;
}

bool GpuMesh::patchWrites(const VertexPatch& patch, std::vector<gpu::BufferWrite>& writes,
                          std::deque<ExtraPatch>& extras) const {
    if (orderId == 0 || patch.orderId != orderId) {
        return false;
    }
    for (const VertexPatch::Range& range : patch.ranges) {
        if (uint64_t{range.firstSlot} + range.count > vertexCount ||
            uint64_t{range.offset} + range.count > patch.positions.size() ||
            uint64_t{range.offset} + range.count > patch.normals.size() ||
            uint64_t{range.offset} + range.count > patch.freeze.size()) {
            return false;
        }
    }
    const ExtraPatch& extra = extras.emplace_back(extraPatch(extraSource, patch));
    // Per buffer the patched slots, then their extras: one vkCmdCopyBuffer per buffer.
    for (const bool normal : {false, true}) {
        const std::vector<Vec3>& values = normal ? patch.normals : patch.positions;
        const gpu::Buffer* buffer = normal ? &normals : &positions;
        for (const VertexPatch::Range& range : patch.ranges) {
            const std::span<const Vec3> data(values.data() + range.offset, range.count);
            writes.push_back({buffer, VkDeviceSize{range.firstSlot} * sizeof(Vec3), std::as_bytes(data)});
        }
        const std::vector<Vec3>& extraValues = normal ? extra.normals : extra.positions;
        for (const ExtraPatch::Run& run : extra.runs) {
            const std::span<const Vec3> data(extraValues.data() + run.offset, run.count);
            writes.push_back(
                {buffer, VkDeviceSize{vertexCount + run.firstExtra} * sizeof(Vec3), std::as_bytes(data)});
        }
    }
    for (const VertexPatch::Range& range : patch.ranges) {
        const std::span<const float> data(patch.freeze.data() + range.offset, range.count);
        writes.push_back({&freeze, VkDeviceSize{range.firstSlot} * sizeof(float), std::as_bytes(data)});
    }
    for (const ExtraPatch::Run& run : extra.runs) {
        const std::span<const float> data(extra.freeze.data() + run.offset, run.count);
        writes.push_back(
            {&freeze, VkDeviceSize{vertexCount + run.firstExtra} * sizeof(float), std::as_bytes(data)});
    }
    // `bounds` stays as uploaded: it only sizes the grid, which follows the model
    // coarsely, and the next full upload (another level shown) renews it.
    return true;
}

} // namespace cumadh::render
