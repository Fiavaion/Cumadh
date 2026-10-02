#pragma once

// A paint channel's textures on the GPU (PRD M4 "8 k paint stroke latency <= 32 ms";
// ADR-019 as amended by the M4 paint slice; render/live_texture.h).
//
// One LiveTexture per UDIM tile of the channel, the channel's side square, in the format
// the material channel it feeds reads (render/texture_data.h texelFormatFor: an 8-bit
// sRGB colour channel stays 8-bit sRGB, the GPU decodes it; 16-bit and float channels
// become half floats). The GPU images start all zero, as the composite does (nothing
// painted), and change only by patches: after paint changed the stack, flush()
// recomposites the dirty 64 x 64 tiles (ChannelStack::updateComposite) and sends each
// UDIM tile's changed blocks with their mip texels (blockLevels, BlockPyramid), exactly the
// bytes a full upload of the composite would put there. resend() sends every painted
// block, for a render thread that started again with empty images.
//
// Threads: flush() and resend() run on the one thread that changes the channel's paint
// at that moment (the stroke worker, or the level worker during undo, redo and layer
// commands; never both, ADR-011), under the mesh lock. tiles() may be called from the UI
// thread: the LiveTextures never change after construction.

#include "app/viewport/vulkan_viewport.h"
#include "core/image/image.h"
#include "core/material/material.h"
#include "paint/channel_stack.h"
#include "render/live_texture.h"
#include "render/pbr_pass.h"
#include "render/texture_data.h"

#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <vector>

namespace cre {
class WorkerPool;
}

namespace cre::app {

class PaintChannelTextures {
  public:
    // Textures for `udims` (every UDIM tile the mesh's UVs use) of `stack`, read by
    // material channel `channel`.
    PaintChannelTextures(const paint::ChannelStack& stack, std::span<const int> udims,
                         MaterialChannel channel);

    MaterialChannel materialChannel() const { return m_channel; }
    // The material binding's tiles for this channel (MaterialBinding::textures).
    std::vector<render::MaterialTextureTile> tiles() const;
    // The LiveTexture of UDIM tile `udim`, or null (the paint smoke reads it back).
    std::shared_ptr<const render::LiveTexture> texture(int udim) const;

    // Recomposites the stack's dirty tiles and sends their regions through `sink`, one
    // patch per UDIM tile. Returns the number of 64 x 64 tiles sent.
    std::size_t flush(paint::ChannelStack& stack, WorkerPool* pool,
                      const VulkanViewport::TexturePatchSink& sink, uint64_t sourceNs);
    // Sends every composite tile again (see above).
    void resend(const paint::ChannelStack& stack, WorkerPool* pool,
                const VulkanViewport::TexturePatchSink& sink);

  private:
    struct Udim {
        std::shared_ptr<render::LiveTexture> texture;
        std::unique_ptr<render::BlockPyramid> pyramid;
    };
    void send(const paint::ChannelStack& stack, std::span<const paint::TileKey> keys, WorkerPool* pool,
              const VulkanViewport::TexturePatchSink& sink, uint64_t sourceNs);

    MaterialChannel m_channel;
    bool m_colour = false; // a colour channel: an sRGB-tagged composite is decoded
    std::map<int, Udim> m_udims;
};

// The composite's tile `key` as a kTextureBlock-square image of the stack's format (zero
// where the composite has none): what blockLevels converts, and what the paint smoke
// compares the GPU's texels with.
Image compositeBlock(const paint::ChannelStack& stack, paint::TileKey key);

// The material channel a paint channel feeds (ADR-019 amendment): Diffuse, Specular,
// Gloss, Bump, Normal, Reflection and Emissive feed the material channels of the same
// names; Opacity and Incandescence (MUDBOX_PARITY §9 "should") have no material channel
// yet and are painted but not shown.
std::optional<MaterialChannel> materialChannelOf(paint::PaintChannel channel);

} // namespace cre::app
