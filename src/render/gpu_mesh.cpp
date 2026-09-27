#include "render/gpu_mesh.h"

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

} // namespace

bool GpuMesh::upload(gpu::Device& device, const Mesh& mesh, std::string& error) {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();

    const uint64_t triangleTotal = triangleCount(mesh);
    if (triangleTotal * 3 > std::numeric_limits<uint32_t>::max()) {
        error = "the mesh has too many triangles to display";
        return false;
    }

    // Each stream is computed, uploaded and freed in turn, so the CPU never holds more
    // than one of them at a time next to the mesh itself.
    bounds = boundsOf(mesh.positions);
    vertexCount = mesh.vertexCount();
    const VkBufferUsageFlags vertexUsage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    const VkBufferUsageFlags indexUsage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    bool ok = createAndUpload(device, positions, vertexUsage, mesh.positions);
    if (ok) {
        ok = createAndUpload(device, normals, vertexUsage, computeVertexNormals(mesh));
    }
    if (ok) {
        const std::vector<uint32_t> triangleIndices = triangulateFaces(mesh);
        triangleIndexCount = static_cast<uint32_t>(triangleIndices.size());
        ok = createAndUpload(device, triangles, indexUsage, triangleIndices);
    }
    if (ok) {
        const std::vector<Edge> edgeList = uniqueEdges(mesh);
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
        static_cast<double>(positions.size() + normals.size() + triangles.size() + edges.size()) /
        (1024.0 * 1024.0);
    spdlog::info("Uploaded mesh: {} vertices, {} triangles, {} edges, {:.1f} MiB of GPU buffers, in {:.2f} s",
                 vertexCount, triangleIndexCount / 3, edgeIndexCount / 2, megabytes, seconds);
    return true;
}

} // namespace cre::render
