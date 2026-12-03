#pragma once

// Graphics pipelines for dynamic rendering (Vulkan 1.3): no VkRenderPass or
// framebuffer objects; the attachment formats are given here and the attachments
// themselves at vkCmdBeginRendering time.
//
// Every pipeline uses dynamic viewport and scissor, so a window resize never needs a
// new pipeline. What a pipeline varies is listed in GraphicsPipelineDesc.

#include "gpu/vulkan_functions.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace cumadh::gpu {

class Device;

// One vertex attribute per buffer binding: binding i feeds shader input location i.
// Separate buffers per attribute ("streams") let positions be updated without
// touching normals, and vice versa.
struct VertexStream {
    uint32_t stride = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
};

struct GraphicsPipelineDesc {
    std::span<const uint32_t> vertexShader;   // SPIR-V words
    std::span<const uint32_t> fragmentShader; // SPIR-V words
    // Values for the fragment shader's specialization constants 0, 1, 2, ... (uint/bool).
    std::vector<uint32_t> fragmentConstants;

    std::vector<VertexStream> vertexStreams; // empty: the shader makes its own vertices
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkCullModeFlags cullMode = VK_CULL_MODE_NONE;

    bool depthTest = true;
    bool depthWrite = true;
    VkCompareOp depthCompare = VK_COMPARE_OP_GREATER_OR_EQUAL; // reversed depth (camera.h)
    // Polygon offset. With reversed depth, negative values push geometry away.
    float depthBiasConstant = 0.0f;
    float depthBiasSlope = 0.0f;

    bool alphaBlend = false; // standard "over" blending of the fragment's alpha
    // "Scale" blending (the viewport filters' composite, ADR-035): result = destination x
    // (source.rgb + source.a), alpha kept, so a factor f in 0..2 written as rgb = min(f, 1),
    // a = max(f - 1, 0) darkens and lightens alike. Not with alphaBlend.
    bool scaleBlend = false;

    VkFormat colorFormat = VK_FORMAT_UNDEFINED;
    // A second colour attachment (location 1), when not UNDEFINED: the viewport filters'
    // normals (ADR-035). It takes the first one's blend state, so no device needs the
    // independentBlend feature; a blended shader writes alpha 0 there to leave it unchanged.
    VkFormat secondColorFormat = VK_FORMAT_UNDEFINED;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;

    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE; // optional, set 0
    uint32_t pushConstantBytes = 0; // one range, visible to vertex and fragment stages
};

// A compute pipeline (Vulkan 1.0 core): one shader, its specialization constants 0, 1, 2,
// ... (each a uint32), one optional descriptor set layout (set 0) and one push-constant
// range visible to the compute stage.
struct ComputePipelineDesc {
    std::span<const uint32_t> shader; // SPIR-V words
    std::vector<uint32_t> constants;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    uint32_t pushConstantBytes = 0;
};

class Pipeline {
  public:
    Pipeline() = default;
    Pipeline(Pipeline&& other) noexcept;
    Pipeline& operator=(Pipeline&& other) noexcept;
    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;
    ~Pipeline();

    explicit operator bool() const { return m_pipeline != VK_NULL_HANDLE; }
    VkPipeline handle() const { return m_pipeline; }
    VkPipelineLayout layout() const { return m_layout; }

  private:
    friend Pipeline createGraphicsPipeline(const Device&, const GraphicsPipelineDesc&, std::string&);
    friend Pipeline createComputePipeline(const Device&, const ComputePipelineDesc&, std::string&);
    void destroy();

    const Device* m_device = nullptr;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};

// Returns an empty Pipeline and sets `error` on failure.
Pipeline createGraphicsPipeline(const Device& device, const GraphicsPipelineDesc& desc, std::string& error);
Pipeline createComputePipeline(const Device& device, const ComputePipelineDesc& desc, std::string& error);

} // namespace cumadh::gpu
