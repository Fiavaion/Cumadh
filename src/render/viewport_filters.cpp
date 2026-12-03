#include "render/viewport_filters.h"

#include "core/math/mat4.h"
#include "gpu/barrier.h"
#include "gpu/device.h"
#include "render/renderer.h"
#include "render/shader_code.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>

namespace cumadh::render {
namespace {

// Laid out as shaders/viewport_filters.comp and .frag declare them.
struct ComputePush {
    float projection[4];  // P00, P11, P22, P23
    float projectionW[4]; // P32, P33, AO radius (view units), AO on
    float params[4];      // cavity strength (0: off), 1 / width, 1 / height, cavity scale (view units)
};
struct CompositePush {
    float params[4]; // AO strength, AO radius (view units), AO on, unused
};
static_assert(sizeof(ComputePush) == 48 && sizeof(CompositePush) == 16);

constexpr VkFormat kResultFormat = VK_FORMAT_R16G16B16A16_SFLOAT; // a required storage format
// Ten bits a component: a normal to about a tenth of a degree, in 4 bytes. Drawing, blending
// and sampling it are required of every device (MoltenVK included); averaging resolve is
// required of every colour attachment format that is not an integer one.
constexpr VkFormat kNormalFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
constexpr uint32_t kGroupSize = 8; // viewport_filters.comp
// The cavity's scale: the length its curvature is measured over, x the scene radius.
constexpr float kCavityScale = 0.02f;

bool hasFeatures(const gpu::Device& device, VkFormat format, VkFormatFeatureFlags wanted) {
    VkFormatProperties properties = {};
    device.vkInstance().vkGetPhysicalDeviceFormatProperties(device.physicalDevice(), format, &properties);
    return (properties.optimalTilingFeatures & wanted) == wanted;
}

float radiusInView(const ViewportFilters& filters, float sceneRadius) {
    return std::max(filters.aoRadius, 0.001f) * std::max(sceneRadius, 1e-6f);
}

} // namespace

VkFormat ViewportFiltersPass::normalFormat(const gpu::Device& device, VkFormat depthFormat) {
    const bool supported =
        hasFeatures(device, depthFormat, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) &&
        hasFeatures(device, kResultFormat,
                    VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) &&
        hasFeatures(device, kNormalFormat,
                    VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
    return supported ? kNormalFormat : VK_FORMAT_UNDEFINED;
}

std::unique_ptr<ViewportFiltersPass> ViewportFiltersPass::create(gpu::Device& device, VkFormat colorFormat,
                                                                 VkFormat depthFormat,
                                                                 VkSampleCountFlagBits samples,
                                                                 std::string& error) {
    std::unique_ptr<ViewportFiltersPass> pass(new ViewportFiltersPass(device));
    pass->m_depthFormat = depthFormat;
    pass->m_samples = samples;
    pass->m_normalFormat = normalFormat(device, depthFormat);
    pass->m_supported = pass->m_normalFormat != VK_FORMAT_UNDEFINED;
    if (!pass->m_supported) {
        spdlog::warn("Viewport filters unavailable: the device cannot sample depth format {}, store {} "
                     "or draw and sample {}",
                     static_cast<int>(depthFormat), static_cast<int>(kResultFormat),
                     static_cast<int>(kNormalFormat));
    }
    if (!pass->createDescriptors(error)) {
        return nullptr;
    }

    gpu::ComputePipelineDesc compute;
    compute.shader = shaders::viewportFiltersComp();
    compute.descriptorSetLayout = pass->m_computeLayout;
    compute.pushConstantBytes = sizeof(ComputePush);
    pass->m_compute = gpu::createComputePipeline(device, compute, error);

    gpu::GraphicsPipelineDesc composite;
    composite.vertexShader = shaders::viewportFiltersVert();
    composite.fragmentShader = shaders::viewportFiltersFrag();
    // On the far plane, "less": only where a surface wrote depth (viewport_filters.frag).
    composite.depthTest = true;
    composite.depthWrite = false;
    composite.depthCompare = VK_COMPARE_OP_LESS;
    composite.scaleBlend = true;
    composite.colorFormat = colorFormat;
    composite.depthFormat = depthFormat;
    composite.samples = samples;
    composite.descriptorSetLayout = pass->m_compositeLayout;
    composite.pushConstantBytes = sizeof(CompositePush);
    if (pass->m_compute) {
        pass->m_composite = gpu::createGraphicsPipeline(device, composite, error);
    }
    return pass->m_composite ? std::move(pass) : nullptr;
}

bool ViewportFiltersPass::createDescriptors(std::string& error) {
    const gpu::DeviceFunctions& vk = m_device.vk();
    VkSamplerCreateInfo samplerInfo = {};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_NEAREST;
    samplerInfo.minFilter = VK_FILTER_NEAREST;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;

    // Compute: 0 the depth (sampled), 1 the result (storage), 2 the normals (sampled).
    // Composite: 0 the result.
    const std::array<VkDescriptorSetLayoutBinding, 3> computeBindings = {
        VkDescriptorSetLayoutBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                     VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        VkDescriptorSetLayoutBinding{1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT,
                                     nullptr},
        VkDescriptorSetLayoutBinding{2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                     VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
    const VkDescriptorSetLayoutBinding compositeBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                                                        VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo computeInfo = {};
    computeInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    computeInfo.bindingCount = static_cast<uint32_t>(computeBindings.size());
    computeInfo.pBindings = computeBindings.data();
    VkDescriptorSetLayoutCreateInfo compositeInfo = computeInfo;
    compositeInfo.bindingCount = 1;
    compositeInfo.pBindings = &compositeBinding;

    const std::array<VkDescriptorPoolSize, 2> poolSizes = {
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3},
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
    VkDescriptorPoolCreateInfo poolInfo = {};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 2;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();

    if (vk.vkCreateSampler(m_device.handle(), &samplerInfo, nullptr, &m_sampler) != VK_SUCCESS ||
        vk.vkCreateDescriptorSetLayout(m_device.handle(), &computeInfo, nullptr, &m_computeLayout) !=
            VK_SUCCESS ||
        vk.vkCreateDescriptorSetLayout(m_device.handle(), &compositeInfo, nullptr, &m_compositeLayout) !=
            VK_SUCCESS ||
        vk.vkCreateDescriptorPool(m_device.handle(), &poolInfo, nullptr, &m_pool) != VK_SUCCESS) {
        error = "could not create the viewport filters' sampler or descriptors";
        return false;
    }
    const std::array<VkDescriptorSetLayout, 2> layouts = {m_computeLayout, m_compositeLayout};
    VkDescriptorSetAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = m_pool;
    allocInfo.descriptorSetCount = 2;
    allocInfo.pSetLayouts = layouts.data();
    std::array<VkDescriptorSet, 2> sets = {};
    if (vk.vkAllocateDescriptorSets(m_device.handle(), &allocInfo, sets.data()) != VK_SUCCESS) {
        error = "could not allocate the viewport filters' descriptor sets";
        return false;
    }
    m_computeSet = sets[0];
    m_compositeSet = sets[1];
    return true;
}

ViewportFiltersPass::~ViewportFiltersPass() {
    m_device.waitIdle();
    const gpu::DeviceFunctions& vk = m_device.vk();
    if (m_pool != VK_NULL_HANDLE) {
        vk.vkDestroyDescriptorPool(m_device.handle(), m_pool, nullptr); // frees the sets
    }
    for (VkDescriptorSetLayout layout : {m_computeLayout, m_compositeLayout}) {
        if (layout != VK_NULL_HANDLE) {
            vk.vkDestroyDescriptorSetLayout(m_device.handle(), layout, nullptr);
        }
    }
    if (m_sampler != VK_NULL_HANDLE) {
        vk.vkDestroySampler(m_device.handle(), m_sampler, nullptr);
    }
}

bool ViewportFiltersPass::prepare(VkExtent2D extent, const gpu::Image* ownDepth, std::string& error) {
    if (!m_supported || extent.width == 0 || extent.height == 0) {
        return false;
    }
    if (ready() && extent.width == m_extent.width && extent.height == m_extent.height) {
        return true;
    }
    // New images: nothing in flight reads the old ones (the renderer frees them with its
    // targets, after waiting, so a size change never gets here with frames in flight that
    // used them; a first preparation has none).
    release();
    if (ownDepth == nullptr) {
        gpu::ImageDesc depth;
        depth.format = m_depthFormat;
        depth.extent = extent;
        depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        depth.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        m_resolvedDepth = m_device.createImage(depth);
        if (!m_resolvedDepth) {
            error = "no memory for the viewport filters' depth";
            return false;
        }
        m_depthView = m_resolvedDepth.view();
    } else {
        m_depthView = ownDepth->view();
    }
    // The normals: drawn at the renderer's sampling, read single-sampled.
    gpu::ImageDesc normals;
    normals.format = m_normalFormat;
    normals.extent = extent;
    normals.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    m_normals = m_device.createImage(normals);
    if (m_samples != VK_SAMPLE_COUNT_1_BIT && m_normals) {
        // Used within the first scope only (cleared, drawn, resolved, not stored): transient.
        normals.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT;
        normals.samples = m_samples;
        m_normalsMultisampled = m_device.createImage(normals);
    }
    if (!m_normals || (m_samples != VK_SAMPLE_COUNT_1_BIT && !m_normalsMultisampled)) {
        release();
        error = "no memory for the viewport filters' normals";
        return false;
    }
    gpu::ImageDesc result;
    result.format = kResultFormat;
    result.extent = extent;
    result.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    m_result = m_device.createImage(result);
    if (!m_result) {
        release();
        error = "no memory for the viewport filters' image";
        return false;
    }
    m_extent = extent;

    const VkDescriptorImageInfo depthInfo{m_sampler, m_depthView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo storageInfo{VK_NULL_HANDLE, m_result.view(), VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo resultInfo{m_sampler, m_result.view(),
                                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo normalsInfo{m_sampler, m_normals.view(),
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    std::array<VkWriteDescriptorSet, 4> writes = {};
    for (VkWriteDescriptorSet& write : writes) {
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    writes[0].dstSet = m_computeSet;
    writes[0].dstBinding = 0;
    writes[0].pImageInfo = &depthInfo;
    writes[1].dstSet = m_computeSet;
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[1].pImageInfo = &storageInfo;
    writes[2].dstSet = m_compositeSet;
    writes[2].dstBinding = 0;
    writes[2].pImageInfo = &resultInfo;
    writes[3].dstSet = m_computeSet;
    writes[3].dstBinding = 2;
    writes[3].pImageInfo = &normalsInfo;
    m_device.vk().vkUpdateDescriptorSets(m_device.handle(), static_cast<uint32_t>(writes.size()),
                                         writes.data(), 0, nullptr);
    spdlog::info("Viewport filters: images made at {} x {}", extent.width, extent.height);
    return true;
}

void ViewportFiltersPass::release() {
    m_resolvedDepth = gpu::Image{};
    m_normals = gpu::Image{};
    m_normalsMultisampled = gpu::Image{};
    m_result = gpu::Image{};
    m_depthView = VK_NULL_HANDLE;
    m_extent = {};
}

VkRenderingAttachmentInfo ViewportFiltersPass::normalAttachment() const {
    VkRenderingAttachmentInfo normals = {};
    normals.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    normals.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    normals.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    normals.clearValue.color = {{0.5f, 0.5f, 1.0f, 0.0f}}; // facing the viewer; never read: no depth
    if (m_normalsMultisampled) {
        normals.imageView = m_normalsMultisampled.view();
        normals.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        // Averaged; the compute pass makes the mean unit length again.
        normals.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        normals.resolveImageView = m_normals.view();
        normals.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    } else {
        normals.imageView = m_normals.view();
        normals.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
    return normals;
}

void ViewportFiltersPass::recordFrameStart(VkCommandBuffer commands) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    const VkPipelineStageFlags2 colorStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    // The normals: read by the previous frame's compute pass, written (drawn or resolved)
    // in the colour attachment output stage.
    gpu::transitionImage(vk, commands,
                         {m_normals.handle(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                          VK_ACCESS_2_NONE, colorStage, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
    if (m_normalsMultisampled) {
        gpu::transitionImage(vk, commands,
                             {m_normalsMultisampled.handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                              VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, colorStage,
                              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, colorStage,
                              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT});
    }
    if (!m_resolvedDepth) {
        return;
    }
    // Written by the depth resolve, which runs in the colour attachment output stage.
    gpu::transitionImage(
        m_device.vk(), commands,
        {m_resolvedDepth.handle(), VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
         VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_NONE,
         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
         VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT});
}

void ViewportFiltersPass::recordCompute(VkCommandBuffer commands, VkImage depthImage, bool ownDepth,
                                        const Mat4& projection, const ViewportFilters& filters,
                                        float sceneRadius) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    const VkPipelineStageFlags2 depthWriteStages =
        VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    gpu::transitionImage(
        vk, commands,
        {depthImage, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, depthWriteStages,
         VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
         VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    // The normals, drawn or resolved by the first scope.
    gpu::transitionImage(vk, commands,
                         {m_normals.handle(), VK_IMAGE_ASPECT_COLOR_BIT,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    // The previous frame's composite read the result: this frame overwrites all of it.
    gpu::transitionImage(vk, commands,
                         {m_result.handle(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_NONE,
                          VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT});

    const ComputePush push{
        {projection.at(0, 0), projection.at(1, 1), projection.at(2, 2), projection.at(2, 3)},
        {projection.at(3, 2), projection.at(3, 3), radiusInView(filters, sceneRadius),
         filters.ambientOcclusion ? 1.0f : 0.0f},
        {filters.cavity ? std::clamp(filters.cavityStrength, 0.0f, 1.0f) : 0.0f,
         1.0f / static_cast<float>(m_extent.width), 1.0f / static_cast<float>(m_extent.height),
         kCavityScale * std::max(sceneRadius, 1e-6f)}};
    vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, m_compute.handle());
    vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, m_compute.layout(), 0, 1,
                               &m_computeSet, 0, nullptr);
    vk.vkCmdPushConstants(commands, m_compute.layout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
    vk.vkCmdDispatch(commands, (m_extent.width + kGroupSize - 1) / kGroupSize,
                     (m_extent.height + kGroupSize - 1) / kGroupSize, 1);

    gpu::transitionImage(vk, commands,
                         {m_result.handle(), VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_GENERAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                          VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT});
    if (ownDepth) { // the second scope depth-tests the overlays against it
        gpu::transitionImage(
            vk, commands,
            {depthImage, VK_IMAGE_ASPECT_DEPTH_BIT, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
             VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
             VK_ACCESS_2_NONE,
             VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
             VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT});
    }
}

void ViewportFiltersPass::recordComposite(VkCommandBuffer commands, const ViewportFilters& filters,
                                          float sceneRadius) const {
    const gpu::DeviceFunctions& vk = m_device.vk();
    const CompositePush push{{std::clamp(filters.aoStrength, 0.0f, 1.0f), radiusInView(filters, sceneRadius),
                              filters.ambientOcclusion ? 1.0f : 0.0f, 0.0f}};
    vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_composite.handle());
    vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_composite.layout(), 0, 1,
                               &m_compositeSet, 0, nullptr);
    vk.vkCmdPushConstants(commands, m_composite.layout(),
                          VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vk.vkCmdDraw(commands, 3, 1, 0, 0);
}

} // namespace cumadh::render
