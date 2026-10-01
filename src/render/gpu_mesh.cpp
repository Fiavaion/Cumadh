#include "render/gpu_mesh.h"

#include "core/bvh/level_bvh.h"
#include "core/bvh/vertex_patch.h"
#include "core/mesh/edges.h"
#include "core/mesh/mesh.h"
#include "core/mesh/normals.h"
#include "core/mesh/triangulate.h"
#include "gpu/device.h"

#include <spdlog/spdlog.h>

#include <chrono>
#include <limits>
#include <span>
#include <vector>

namespace cre::render {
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

// Uploads `values` (one per vertex) into a new vertex buffer, in `order`'s slot order
// if given.
template <typename T>
bool uploadVertexStream(gpu::Device& device, gpu::Buffer& buffer, const std::vector<T>& values,
                        const LevelBvh* order) {
    const VkBufferUsageFlags usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (order == nullptr) {
        return createAndUpload(device, buffer, usage, values);
    }
    std::vector<T> ordered(values.size());
    const std::span<const uint32_t> slotVertex = order->slotVertex();
    for (std::size_t slot = 0; slot < ordered.size(); ++slot) {
        ordered[slot] = values[slotVertex[slot]];
    }
    return createAndUpload(device, buffer, usage, ordered);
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

    // Each stream is computed, uploaded and freed in turn, so the CPU never holds more
    // than one of them at a time next to the mesh itself.
    bounds = boundsOf(mesh.positions);
    vertexCount = mesh.vertexCount();
    orderId = order != nullptr ? order->orderId() : 0;
    const auto slot = [order](uint32_t vertex) { return order != nullptr ? order->slotOf(vertex) : vertex; };
    const VkBufferUsageFlags indexUsage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    bool ok = uploadVertexStream(device, positions, mesh.positions, order);
    if (ok) {
        ok = uploadVertexStream(device, normals, computeVertexNormals(mesh), order);
    }
    if (ok) { // a level without a mask shows none (all zero)
        ok = mesh.freeze.size() == mesh.positions.size()
                 ? uploadVertexStream(device, freeze, mesh.freeze, order)
                 : uploadVertexStream(device, freeze, std::vector<float>(mesh.positions.size(), 0.0f), order);
    }
    if (ok) {
        std::vector<uint32_t> triangleIndices = triangulateFaces(mesh);
        for (uint32_t& index : triangleIndices) {
            index = slot(index);
        }
        triangleIndexCount = static_cast<uint32_t>(triangleIndices.size());
        ok = createAndUpload(device, triangles, indexUsage, triangleIndices);
    }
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
    const double megabytes = static_cast<double>(positions.size() + normals.size() + freeze.size() +
                                                 triangles.size() + edges.size()) /
                             (1024.0 * 1024.0);
    spdlog::info("Uploaded mesh: {} vertices, {} triangles, {} edges, {:.1f} MiB of GPU buffers, in {:.2f} s",
                 vertexCount, triangleIndexCount / 3, edgeIndexCount / 2, megabytes, seconds);
    return true;
}

bool GpuMesh::patchWrites(const VertexPatch& patch, std::vector<gpu::BufferWrite>& writes) const {
    if (orderId == 0 || patch.orderId != orderId) {
        return false;
    }
    const std::size_t first = writes.size();
    // All positions, then all normals, then the mask: one vkCmdCopyBuffer per buffer.
    for (const bool normal : {false, true}) {
        const std::vector<Vec3>& values = normal ? patch.normals : patch.positions;
        for (const VertexPatch::Range& range : patch.ranges) {
            if (uint64_t{range.firstSlot} + range.count > vertexCount ||
                uint64_t{range.offset} + range.count > values.size()) {
                writes.resize(first);
                return false;
            }
            const std::span<const Vec3> data(values.data() + range.offset, range.count);
            writes.push_back({normal ? &normals : &positions, VkDeviceSize{range.firstSlot} * sizeof(Vec3),
                              std::as_bytes(data)});
        }
    }
    for (const VertexPatch::Range& range : patch.ranges) {
        if (uint64_t{range.offset} + range.count > patch.freeze.size()) {
            writes.resize(first);
            return false;
        }
        const std::span<const float> data(patch.freeze.data() + range.offset, range.count);
        writes.push_back({&freeze, VkDeviceSize{range.firstSlot} * sizeof(float), std::as_bytes(data)});
    }
    // `bounds` stays as uploaded: it only sizes the grid, which follows the model
    // coarsely, and the next full upload (another level shown) renews it.
    return true;
}

} // namespace cre::render
