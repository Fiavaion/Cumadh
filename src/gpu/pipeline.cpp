#include "gpu/pipeline.h"

#include "gpu/device.h"

#include <utility>

namespace cumadh::gpu {
namespace {

VkShaderModule createShaderModule(const Device& device, std::span<const uint32_t> spirv) {
    VkShaderModuleCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = spirv.size_bytes();
    info.pCode = spirv.data();
    VkShaderModule module = VK_NULL_HANDLE;
    if (device.vk().vkCreateShaderModule(device.handle(), &info, nullptr, &module) != VK_SUCCESS) {
        return VK_NULL_HANDLE;
    }
    return module;
}

} // namespace

Pipeline createGraphicsPipeline(const Device& device, const GraphicsPipelineDesc& desc, std::string& error) {
    const DeviceFunctions& vk = device.vk();
    Pipeline pipeline;
    pipeline.m_device = &device;

    // Layout: an optional descriptor set and one push-constant range.
    VkPushConstantRange pushRange = {};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pushRange.size = desc.pushConstantBytes;
    VkPipelineLayoutCreateInfo layoutInfo = {};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = desc.descriptorSetLayout != VK_NULL_HANDLE ? 1 : 0;
    layoutInfo.pSetLayouts = &desc.descriptorSetLayout;
    layoutInfo.pushConstantRangeCount = desc.pushConstantBytes > 0 ? 1 : 0;
    layoutInfo.pPushConstantRanges = &pushRange;
    if (vk.vkCreatePipelineLayout(device.handle(), &layoutInfo, nullptr, &pipeline.m_layout) != VK_SUCCESS) {
        error = "vkCreatePipelineLayout failed";
        return Pipeline{};
    }

    const VkShaderModule vertexModule = createShaderModule(device, desc.vertexShader);
    const VkShaderModule fragmentModule = createShaderModule(device, desc.fragmentShader);
    const auto destroyModules = [&] {
        vk.vkDestroyShaderModule(device.handle(), vertexModule, nullptr);
        vk.vkDestroyShaderModule(device.handle(), fragmentModule, nullptr);
    };
    if (vertexModule == VK_NULL_HANDLE || fragmentModule == VK_NULL_HANDLE) {
        destroyModules();
        error = "vkCreateShaderModule failed";
        return Pipeline{};
    }

    std::vector<VkSpecializationMapEntry> constantEntries;
    for (uint32_t i = 0; i < desc.fragmentConstants.size(); ++i) {
        constantEntries.push_back({i, i * static_cast<uint32_t>(sizeof(uint32_t)), sizeof(uint32_t)});
    }
    VkSpecializationInfo constants = {};
    constants.mapEntryCount = static_cast<uint32_t>(constantEntries.size());
    constants.pMapEntries = constantEntries.data();
    constants.dataSize = desc.fragmentConstants.size() * sizeof(uint32_t);
    constants.pData = desc.fragmentConstants.data();

    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertexModule;
    stages[0].pName = "main";
    stages[1] = stages[0];
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragmentModule;
    stages[1].pSpecializationInfo = desc.fragmentConstants.empty() ? nullptr : &constants;

    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    for (uint32_t i = 0; i < desc.vertexStreams.size(); ++i) {
        bindings.push_back({i, desc.vertexStreams[i].stride, VK_VERTEX_INPUT_RATE_VERTEX});
        attributes.push_back({i, i, desc.vertexStreams[i].format, 0});
    }
    VkPipelineVertexInputStateCreateInfo vertexInput = {};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = static_cast<uint32_t>(bindings.size());
    vertexInput.pVertexBindingDescriptions = bindings.data();
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
    vertexInput.pVertexAttributeDescriptions = attributes.data();

    VkPipelineInputAssemblyStateCreateInfo inputAssembly = {};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = desc.topology;

    VkPipelineViewportStateCreateInfo viewport = {};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo raster = {};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = desc.cullMode;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.depthBiasEnable =
        desc.depthBiasConstant != 0.0f || desc.depthBiasSlope != 0.0f ? VK_TRUE : VK_FALSE;
    raster.depthBiasConstantFactor = desc.depthBiasConstant;
    raster.depthBiasSlopeFactor = desc.depthBiasSlope;
    raster.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo multisample = {};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = desc.samples;

    VkPipelineDepthStencilStateCreateInfo depth = {};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = desc.depthTest ? VK_TRUE : VK_FALSE;
    depth.depthWriteEnable = desc.depthWrite ? VK_TRUE : VK_FALSE;
    depth.depthCompareOp = desc.depthCompare;

    VkPipelineColorBlendAttachmentState blendAttachment = {};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                     VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (desc.alphaBlend) {
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    } else if (desc.scaleBlend) {
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR; // dst x src.rgb
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; // + dst x src.a
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    const bool second = desc.secondColorFormat != VK_FORMAT_UNDEFINED;
    const VkPipelineColorBlendAttachmentState blendAttachments[2] = {blendAttachment, blendAttachment};
    const VkFormat colorFormats[2] = {desc.colorFormat, desc.secondColorFormat};
    VkPipelineColorBlendStateCreateInfo blend = {};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = second ? 2 : 1;
    blend.pAttachments = blendAttachments;

    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic = {};
    dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    // Dynamic rendering: the attachment formats replace a render pass.
    VkPipelineRenderingCreateInfo rendering = {};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = second ? 2 : 1;
    rendering.pColorAttachmentFormats = colorFormats;
    rendering.depthAttachmentFormat = desc.depthFormat;

    VkGraphicsPipelineCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &rendering;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vertexInput;
    info.pInputAssemblyState = &inputAssembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = pipeline.m_layout;

    const VkResult status = vk.vkCreateGraphicsPipelines(device.handle(), VK_NULL_HANDLE, 1, &info, nullptr,
                                                         &pipeline.m_pipeline);
    destroyModules();
    if (status != VK_SUCCESS) {
        error =
            "vkCreateGraphicsPipelines failed (VkResult " + std::to_string(static_cast<int>(status)) + ")";
        return Pipeline{};
    }
    return pipeline;
}

Pipeline createComputePipeline(const Device& device, const ComputePipelineDesc& desc, std::string& error) {
    const DeviceFunctions& vk = device.vk();
    Pipeline pipeline;
    pipeline.m_device = &device;

    VkPushConstantRange pushRange = {};
    pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushRange.size = desc.pushConstantBytes;
    VkPipelineLayoutCreateInfo layoutInfo = {};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = desc.descriptorSetLayout != VK_NULL_HANDLE ? 1 : 0;
    layoutInfo.pSetLayouts = &desc.descriptorSetLayout;
    layoutInfo.pushConstantRangeCount = desc.pushConstantBytes > 0 ? 1 : 0;
    layoutInfo.pPushConstantRanges = &pushRange;
    if (vk.vkCreatePipelineLayout(device.handle(), &layoutInfo, nullptr, &pipeline.m_layout) != VK_SUCCESS) {
        error = "vkCreatePipelineLayout failed";
        return Pipeline{};
    }
    const VkShaderModule module = createShaderModule(device, desc.shader);
    if (module == VK_NULL_HANDLE) {
        error = "vkCreateShaderModule failed";
        return Pipeline{};
    }

    std::vector<VkSpecializationMapEntry> constantEntries;
    for (uint32_t i = 0; i < desc.constants.size(); ++i) {
        constantEntries.push_back({i, i * static_cast<uint32_t>(sizeof(uint32_t)), sizeof(uint32_t)});
    }
    VkSpecializationInfo constants = {};
    constants.mapEntryCount = static_cast<uint32_t>(constantEntries.size());
    constants.pMapEntries = constantEntries.data();
    constants.dataSize = desc.constants.size() * sizeof(uint32_t);
    constants.pData = desc.constants.data();

    VkComputePipelineCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = module;
    info.stage.pName = "main";
    info.stage.pSpecializationInfo = desc.constants.empty() ? nullptr : &constants;
    info.layout = pipeline.m_layout;
    const VkResult status =
        vk.vkCreateComputePipelines(device.handle(), VK_NULL_HANDLE, 1, &info, nullptr, &pipeline.m_pipeline);
    vk.vkDestroyShaderModule(device.handle(), module, nullptr);
    if (status != VK_SUCCESS) {
        error = "vkCreateComputePipelines failed (VkResult " + std::to_string(static_cast<int>(status)) + ")";
        return Pipeline{};
    }
    return pipeline;
}

Pipeline::Pipeline(Pipeline&& other) noexcept { *this = std::move(other); }

Pipeline& Pipeline::operator=(Pipeline&& other) noexcept {
    if (this != &other) {
        destroy();
        m_device = std::exchange(other.m_device, nullptr);
        m_layout = std::exchange(other.m_layout, VK_NULL_HANDLE);
        m_pipeline = std::exchange(other.m_pipeline, VK_NULL_HANDLE);
    }
    return *this;
}

Pipeline::~Pipeline() { destroy(); }

void Pipeline::destroy() {
    if (m_device == nullptr) {
        return;
    }
    if (m_pipeline != VK_NULL_HANDLE) {
        m_device->vk().vkDestroyPipeline(m_device->handle(), m_pipeline, nullptr);
        m_pipeline = VK_NULL_HANDLE;
    }
    if (m_layout != VK_NULL_HANDLE) {
        m_device->vk().vkDestroyPipelineLayout(m_device->handle(), m_layout, nullptr);
        m_layout = VK_NULL_HANDLE;
    }
}

} // namespace cumadh::gpu
