#pragma once

// The stencil overlay (MUDBOX_PARITY §5 "Stencils (screen-projected)"; "Show/hide Q"):
// the active stencil drawn over the scene in screen space, semi-transparent, so the user
// sees where brushes will be modulated: white where they act fully, black where not.
// It is drawn after the grid and before the brush cursor, without a depth test.
//
// The image is greyscale, one byte per texel, uploaded once when it changes (on the
// render thread, before a frame is recorded: setImage). Placement is per frame, in
// framebuffer pixels: the mapping of sculpt/stencil.h (uv = 0.5 + (p - centre).axisU,
// (p - centre).axisV), so the overlay lies exactly where strokes look the stencil up.

#include "gpu/pipeline.h"
#include "gpu/resources.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace cumadh::gpu {
class Device;
}

namespace cumadh::render {

// A greyscale image for the overlay: width x height bytes, top row first.
struct OverlayImage {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> grey;
};

struct StencilOverlay {
    bool visible = false;
    std::shared_ptr<const OverlayImage> image;
    float centre[2] = {0.0f, 0.0f}; // the image centre, framebuffer pixels, y down
    float axisU[2] = {0.0f, 0.0f};  // u per framebuffer pixel
    float axisV[2] = {0.0f, 0.0f};  // v per framebuffer pixel
    bool tile = false;
    bool invert = false;
    float alpha = 0.4f; // how strongly the overlay covers the scene

    friend bool operator==(const StencilOverlay&, const StencilOverlay&) = default;
};

class StencilOverlayPass {
  public:
    static std::unique_ptr<StencilOverlayPass> create(gpu::Device& device, VkFormat colorFormat,
                                                      bool srgbTarget, VkFormat depthFormat,
                                                      VkSampleCountFlagBits samples, std::string& error);
    ~StencilOverlayPass();
    StencilOverlayPass(const StencilOverlayPass&) = delete;
    StencilOverlayPass& operator=(const StencilOverlayPass&) = delete;

    // Uploads `image` unless it is the one already on the GPU (null frees it). Waits for
    // the GPU before replacing an image a frame may still read. Not inside a recording.
    // An image that failed to upload is not tried again (nothing is drawn for it).
    bool setImage(const std::shared_ptr<const OverlayImage>& image, std::string& error);
    // Draws the overlay if it is visible and its image is the uploaded one.
    void record(VkCommandBuffer commands, const StencilOverlay& overlay) const;

  private:
    explicit StencilOverlayPass(gpu::Device& device) : m_device(device) {}

    gpu::Device& m_device;
    gpu::Pipeline m_pipeline;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    gpu::Image m_image;
    std::shared_ptr<const OverlayImage> m_uploaded; // what m_image holds
};

} // namespace cumadh::render
