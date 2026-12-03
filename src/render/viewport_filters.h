#pragma once

// The viewport filters (MUDBOX_PARITY §10 "Viewport filters: Ambient Occlusion (SSAO) ...
// Cavity (should)"; ADR-035): screen-space ambient occlusion and cavity, drawn by the
// renderer (render/renderer.h) between the surfaces and the overlays when either is on.
//
// On a filtered frame the renderer's first rendering scope has a second colour attachment
// (normalAttachment()): the surfaces' shaders write their view-space normal into it (the
// interpolated one, or the facet's in Flat shading), multisampled and averaged into this
// pass's single-sample normal image, or written there directly at 1x. The scope ends after
// the surfaces, with the depth resolved (sample 0) into this pass's single-sample depth
// image (at 1x the renderer's own depth, made sampleable, is read instead). recordCompute()
// then runs one compute pass over depth and normals (shaders/viewport_filters.comp: ambient
// obscurance and the normals' curvature) into an RGBA16F image, and the second scope begins
// with recordComposite() (shaders/viewport_filters.frag: a 4 x 4 depth-aware blur and a
// multiply into the colour target).
//
// The images are made the first time a frame wants a filter (prepare), at the renderer's
// size, and freed when the filters are turned off or with the renderer's targets (release,
// after the GPU is idle), so with the filters off none of them exists and the frame is
// recorded as before.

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
    // The normals attachment's format, or UNDEFINED where the device lacks a format the
    // filters need (the depth sampled; the result stored; the normals drawn, blended,
    // resolved and sampled): then the filters stay off.
    static VkFormat normalFormat(const gpu::Device& device, VkFormat depthFormat);

    // Null with `error` if the pipelines cannot be made. `supported()` may still be false
    // (normalFormat() is UNDEFINED; logged here).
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
    bool ready() const { return m_result && m_normals && m_depthView != VK_NULL_HANDLE; }
    // Frees the images. The caller has waited for the GPU.
    void release();

    // The single-sample depth the first scope resolves into (null when the renderer's own
    // depth is read).
    const gpu::Image& resolvedDepth() const { return m_resolvedDepth; }

    // The first scope's second colour attachment: cleared, drawn by the surfaces, resolved
    // (averaged) into the normal image when multisampled.
    VkRenderingAttachmentInfo normalAttachment() const;

    // Start of frame: the depth resolve target's and the normals' old contents are
    // discarded, after the previous frame's compute pass read them.
    void recordFrameStart(VkCommandBuffer commands) const;
    // Between the scopes: depth and normals to SHADER_READ_ONLY, the compute pass, its result
    // ready for the composite. `depthImage` is the image the pass reads (the resolve target or
    // the renderer's own, which goes back to DEPTH_ATTACHMENT_OPTIMAL after).
    void recordCompute(VkCommandBuffer commands, VkImage depthImage, bool ownDepth, const Mat4& projection,
                       const ViewportFilters& filters, float sceneRadius) const;
    // First thing in the second scope: multiplies the surfaces by the filters' factor.
    // `sceneRadius` sets the AO radius and the cavity scale, both fractions of it.
    void recordComposite(VkCommandBuffer commands, const ViewportFilters& filters, float sceneRadius) const;

  private:
    explicit ViewportFiltersPass(gpu::Device& device) : m_device(device) {}
    bool createDescriptors(std::string& error);

    gpu::Device& m_device;
    VkFormat m_depthFormat = VK_FORMAT_UNDEFINED;
    VkFormat m_normalFormat = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits m_samples = VK_SAMPLE_COUNT_1_BIT;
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
    gpu::Image m_normals;                     // A2B10G10R10: view-space normal x 0.5 + 0.5
    gpu::Image m_normalsMultisampled;         // multisampled renderers only; transient
    gpu::Image m_result;                      // RGBA16F: AO, cavity, view z, surface
    VkExtent2D m_extent{};
};

} // namespace cumadh::render
