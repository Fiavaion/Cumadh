#include "paint/uv_coverage.h"

#include "core/math/worker_pool.h"
#include "core/mesh/mesh.h"
#include "paint/uv_raster.h"

#include <atomic>
#include <bit>
#include <map>
#include <memory>

namespace cumadh::paint {

UvCoverage UvCoverage::build(const Mesh& mesh, int side, WorkerPool* pool) {
    UvCoverage coverage;
    coverage.m_side = side;
    if (mesh.uvs.size() != mesh.corners.size() || mesh.uvs.empty()) {
        return coverage;
    }
    const std::size_t wordsPerUdim =
        static_cast<std::size_t>(side / 64) * static_cast<std::size_t>(side / 64) * 64;

    // The UDIM tiles first (serially, so the map is not changed while threads write).
    // Threads set bits in std::atomic storage (libc++ 18 has no std::atomic_ref, as
    // level_bvh.cpp notes), copied into the plain words once every thread has joined.
    std::map<int, std::unique_ptr<std::atomic<uint64_t>[]>> shared;
    for (uint32_t face = 0; face < mesh.faceCount(); ++face) {
        const uint32_t corners = mesh.faces[face].cornerCount;
        for (uint32_t i = 0; i + 2 < corners; ++i) {
            int udim = 0;
            Vec2 t[3];
            if (faceTriangleTexels(mesh, face, i, side, udim, t) && shared.count(udim) == 0) {
                shared[udim].reset(new std::atomic<uint64_t>[wordsPerUdim]);
                for (std::size_t w = 0; w < wordsPerUdim; ++w) {
                    shared[udim][w].store(0, std::memory_order_relaxed);
                }
            }
        }
    }

    const auto chunk = [&](std::size_t begin, std::size_t end) {
        for (std::size_t face = begin; face < end; ++face) {
            const uint32_t corners = mesh.faces[face].cornerCount;
            for (uint32_t i = 0; i + 2 < corners; ++i) {
                int udim = 0;
                Vec2 t[3];
                if (!faceTriangleTexels(mesh, static_cast<uint32_t>(face), i, side, udim, t)) {
                    continue;
                }
                std::atomic<uint64_t>* bits = shared.find(udim)->second.get();
                const float area = signedArea2(t);
                const TexelRect r = texelBounds(t, 0, side);
                for (int y = r.y0; y < r.y1; ++y) {
                    for (int x = r.x0; x < r.x1; ++x) {
                        Barycentric w;
                        if (texelInside(t, area, x, y, w)) {
                            bits[wordIndex(side, x, y)].fetch_or(uint64_t{1} << (x % 64),
                                                                 std::memory_order_relaxed);
                        }
                    }
                }
            }
        }
    };
    if (pool != nullptr) {
        pool->parallelFor(mesh.faceCount(), 4096, chunk);
    } else {
        chunk(0, mesh.faceCount());
    }
    for (const auto& [udim, bits] : shared) {
        std::vector<uint64_t>& words = coverage.m_bits[udim];
        words.resize(wordsPerUdim);
        for (std::size_t w = 0; w < wordsPerUdim; ++w) {
            words[w] = bits[w].load(std::memory_order_relaxed);
        }
    }
    return coverage;
}

const uint64_t* UvCoverage::tileRows(int udim, uint32_t tileIndex) const {
    const auto it = m_bits.find(udim);
    return it == m_bits.end() ? nullptr : it->second.data() + static_cast<std::size_t>(tileIndex) * 64;
}

std::vector<int> UvCoverage::udims() const {
    std::vector<int> out;
    for (const auto& [udim, bits] : m_bits) {
        out.push_back(udim);
    }
    return out;
}

uint64_t UvCoverage::coveredTexels() const {
    uint64_t count = 0;
    for (const auto& [udim, bits] : m_bits) {
        for (const uint64_t word : bits) {
            count += static_cast<uint64_t>(std::popcount(word));
        }
    }
    return count;
}

std::size_t UvCoverage::byteSize() const {
    std::size_t bytes = sizeof(UvCoverage);
    for (const auto& [udim, bits] : m_bits) {
        bytes += bits.capacity() * sizeof(uint64_t);
    }
    return bytes;
}

} // namespace cumadh::paint
