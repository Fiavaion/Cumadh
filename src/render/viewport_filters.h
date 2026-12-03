#pragma once

// The viewport filters (MUDBOX_PARITY §10 "Viewport filters: Ambient Occlusion (SSAO) ...
// Cavity (should)"; ADR-035): screen-space ambient occlusion and cavity, drawn by the
// renderer (render/renderer.h) between the surfaces and the overlays when either is on.
//
// The renderer ends its first rendering scope after the surfaces, with the depth resolved
// (sample 0) into this pass's single-sample depth image (at 1x sampling the renderer's own
// depth, made sampleable, is read instead). recordCompute() then runs one compute pass over
// it (shaders/viewport_filters.comp: hemisphere occlusion and normal curvature from depth)
// into an RGBA16F image, and the second scope begins with recordComposite() (shaders/
// viewport_filters.frag: a 4 x 4 depth-aware blur and a multiply into the colour target).
//
// The images are made the first time a frame wants a filter (prepare), at the renderer's
// size, and freed with the renderer's targets (release, after the GPU is idle), so with
// the filters off nothing is allocated and the frame is recorded as before.

#include "gpu/pipeline.h"
#include "gpu/resources.h"

#include <memory>
#include <string>

namespace cumadh {
struct Mat4;
}

namespace cumadh::gpu {
class Device;
}

namespace cumadh::render {

struct ViewportFilters;

class ViewportFiltersPass {
  public:
    // Null with `error` if the pipelines cannot be made. `supported()` may still be false
    // (formats the device cannot sample or store): then the filters stay off.
    static std::unique_ptr<ViewportFiltersPass> create(gpu::Device& device, VkFormat colorFormat,
                                                       VkFormat depthFormat, VkSampleCountFlagBits samples,
                                                       std::string& error);
    ~ViewportFiltersPass();
    ViewportFiltersPass(const ViewportFiltersPass&) = delete;
    ViewportFiltersPass& operator=(const ViewportFiltersPass&) = delete;

    bool supported() const { return m_supported; }

    // Makes the images for `extent` if they are missing. `ownDepth`: the renderer's depth
    // target when it is single-sampled (read directly); null to resolve into this pass's.
    // Not inside a recording.
    bool prepare(VkExtent2D extent, const gpu::Image* ownDepth, std::string& error);
    bool ready() const { return m_result && m_depthView != VK_NULL_HANDLE; }
    // Frees the images. The caller has waited for the GPU.
    void release();

    // The single-sample depth the first scope resolves into (null when the renderer's own
    // depth is read).
    const gpu::Image& resolvedDepth() const { return m_resolvedDepth; }

    // Start of frame: the resolve target's old contents are discarded, after the previous
    // frame's compute pass read them.
    void recordFrameStart(VkCommandBuffer commands) const;
    // Between the scopes: the depth to SHADER_READ_ONLY, the compute pass, its result ready
    // for the composite. `depthImage` is the image the pass reads (the resolve target or
    // the renderer's own, which goes back to DEPTH_ATTACHMENT_OPTIMAL after).
    void recordCompute(VkCommandBuffer commands, VkImage depthImage, bool ownDepth, const Mat4& projection,
                       const ViewportFilters& filters, float sceneRadius) const;
    // First thing in the second scope: multiplies the surfaces by the filters' factor.
    void recordComposite(VkCommandBuffer commands, const ViewportFilters& filters, float sceneRadius) const;

  private:
    explicit ViewportFiltersPass(gpu::Device& device) : m_device(device) {}
    bool createDescriptors(std::string& error);

    gpu::Device& m_device;
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;
    bool m_supported = false;
    VkSampler m_sampler = VK_NULL_HANDLE; // nearest: both images are read with texelFetch
    VkDescriptorSetLayout m_computeLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_compositeLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_computeSet = VK_NULL_HANDLE;
    VkDescriptorSet m_compositeSet = VK_NULL_HANDLE;
    gpu::Pipeline m_compute;
    gpu::Pipeline m_composite;

    gpu::Image m_resolvedDepth;               // multisampled renderers only
    VkImageView m_depthView = VK_NULL_HANDLE; // what the compute pass reads
    gpu::Image m_result;                      // RGBA16F: AO, cavity, view z, surface
    VkExtent2D m_extent{};
};

} // namespace cumadh::render
