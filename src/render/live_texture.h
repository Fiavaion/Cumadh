#pragma once

// Textures the app changes in place, region by region: a paint channel's composite, one
// texture per UDIM tile (PRD M4 "8 k paint stroke latency <= 32 ms"; ADR-019 and its
// amendment in the M4 paint slice; ARCHITECTURE §6 partial updates).
//
// A LiveTexture is only an identity and a shape (side, format). The GPU image behind it
// is made all zero (transparent: nothing painted) the first time a material uses it
// (PbrPass), and from then on written only by TexturePatches: rectangles of mip levels
// (render/texture_data.h blockLevels and BlockPyramid), recorded into a frame's command
// buffer through that frame slot's staging buffer as the vertex patches are (LESSON-
// PERF-006), so a dab uploads its 64 x 64 tiles and their mip texels, never the whole
// 8 k image. Patches of one texture are applied in the order they were made; the paint
// side makes every change of a channel on one thread at a time (the stroke worker, or the
// level worker during undo), so that order is the order of the changes.
//
// The store keeps one image per live LiveTexture and lets it go when the LiveTexture is
// gone (collect()). A patch for a texture whose image does not exist yet waits on the
// render thread until a material uses it (render_thread.h); a patch for a texture that is
// gone is dropped.
//
// Render thread only (the device's thread).

#include "gpu/resources.h"
#include "render/texture_data.h"

#include <cstddef>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace cumadh::gpu {
class Device;
}

namespace cumadh::render {

struct LiveTexture {
    int side = 0; // square, a power of two of at least kTextureBlock
    TexelFormat format = TexelFormat::Rgba8Unorm;
};

struct TexturePatch {
    std::weak_ptr<const LiveTexture> texture;
    std::vector<TextureRegion> regions; // applied in order
};

class LiveTextureStore {
  public:
    explicit LiveTextureStore(gpu::Device& device) : m_device(device) {}

    // The image of `texture`, made (all zero, every mip level, ready to sample) on first
    // use. Null, with `error`, if there is no GPU memory for it.
    std::shared_ptr<const gpu::Image> image(const std::shared_ptr<const LiveTexture>& texture,
                                            std::string& error);
    bool has(const LiveTexture* texture) const { return m_images.find(texture) != m_images.end(); }
    // Lets go of the images of textures that are gone.
    void collect();

    // The staging bytes record() needs for `patches`.
    static std::size_t stagingBytes(std::span<const TexturePatch* const> patches);
    // Records into `commands` the copies of every region of `patches` (whose textures
    // this store has), oldest first: the bytes go into `staging` now (host-visible,
    // mapped, a transfer source, at least stagingBytes, not in use by the GPU); per image,
    // a barrier after earlier frames' shader reads, the copies (a region written twice in
    // these patches only once, with its newest bytes), and a barrier before later shader
    // reads. False, with nothing recorded, if staging is too small.
    bool record(VkCommandBuffer commands, const gpu::Buffer& staging,
                std::span<const TexturePatch* const> patches) const;

    // Copies the rectangle (x, y, width, height) of mip level `level` of `texture`'s image
    // back to the CPU (tightly packed texels) and waits: the paint smoke's readback.
    bool read(const LiveTexture* texture, int level, int x, int y, int width, int height,
              std::vector<std::byte>& out, std::string& error);

  private:
    struct Entry {
        std::weak_ptr<const LiveTexture> source;
        std::shared_ptr<gpu::Image> image;
    };

    gpu::Device& m_device;
    std::map<const LiveTexture*, Entry> m_images;
};

} // namespace cumadh::render
