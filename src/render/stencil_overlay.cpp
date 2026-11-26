#include "render/stencil_overlay.h"

#include "gpu/device.h"
#include "render/shader_code.h"

#include <span>

namespace cumadh::render {
namespace {

// Laid out as shaders/stencil_overlay.frag declares it.
struct OverlayPush {
    float centre[4]; // x, y, unused, unused
    float axes[4];   // axisU, axisV
    float params[4]; // tile, invert, alpha, unused
};
static_assert(sizeof(OverlayPush) == 48);

} // namespace

std::unique_ptr<StencilOverlayPass> StencilOverlayPass::create(gpu::Device& device, VkFormat colorFormat,
                                                               bool srgbTarget, VkFormat depthFormat,
                                                               VkSampleCountFlagBits samples,
                                                               std::string& error) {
    std::unique_ptr<StencilOverlayPass> pass(new StencilOverlayPass(device));
    const gpu::DeviceFunctions& vk = device.vk();

    VkSamplerCreateInfo samplerInfo = {};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT; // the Tile option (§5)
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;

    VkDescriptorSetLayoutBinding binding = {};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo layoutInfo = {};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &binding;

    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo poolInfo = {};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;

    if (vk.vkCreateSampler(device.handle(), &samplerInfo, nullptr, &pass->m_sampler) != VK_SUCCESS ||
        vk.vkCreateDescriptorSetLayout(device.handle(), &layoutInfo, nullptr, &pass->m_setLayout) !=
            VK_SUCCESS ||
        vk.vkCreateDescriptorPool(device.handle(), &poolInfo, nullptr, &pass->m_pool) != VK_SUCCESS) {
        error = "could not create the stencil overlay's sampler or descriptors";
        return nullptr;
    }
    VkDescriptorSetAllocateInfo allocInfo = {};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = pass->m_pool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &pass->m_setLayout;
    if (vk.vkAllocateDescriptorSets(device.handle(), &allocInfo, &pass->m_set) != VK_SUCCESS) {
        error = "could not allocate the stencil overlay's descriptor set";
        return nullptr;
    }

    gpu::GraphicsPipelineDesc desc;
    desc.vertexShader = shaders::stencilOverlayVert();
    desc.fragmentShader = shaders::stencilOverlayFrag();
    desc.fragmentConstants = {srgbTarget ? 1u : 0u};
    desc.depthTest = false; // over the scene
    desc.depthWrite = false;
    desc.alphaBlend = true;
    desc.colorFormat = colorFormat;
    desc.depthFormat = depthFormat;
    desc.samples = samples;
    desc.descriptorSetLayout = pass->m_setLayout;
    desc.pushConstantBytes = sizeof(OverlayPush);
    pass->m_pipeline = gpu::createGraphicsPipeline(device, desc, error);
    if (!pass->m_pipeline) {
        return nullptr;
    }
    return pass;
}

StencilOverlayPass::~StencilOverlayPass() {
    m_device.waitIdle();
    const gpu::DeviceFunctions& vk = m_device.vk();
    if (m_pool != VK_NULL_HANDLE) {
        vk.vkDestroyDescriptorPool(m_device.handle(), m_pool, nullptr); // frees m_set
    }
    if (m_setLayout != VK_NULL_HANDLE) {
        vk.vkDestroyDescriptorSetLayout(m_device.handle(), m_setLayout, nullptr);
    }
    if (m_sampler != VK_NULL_HANDLE) {
        vk.vkDestroySampler(m_device.handle(), m_sampler, nullptr);
    }
}

bool StencilOverlayPass::setImage(const std::shared_ptr<const OverlayImage>& image, std::string& error) {
    if (image == m_uploaded) {
        return true;
    }
    if (m_image) {
        m_device.waitIdle(); // frames in flight may still sample the old image
        m_image = gpu::Image{};
    }
    m_uploaded = nullptr;
    if (image == nullptr || image->width == 0 || image->height == 0 ||
        image->grey.size() != static_cast<std::size_t>(image->width) * image->height) {
        return image == nullptr;
    }
    gpu::ImageDesc desc;
    desc.format = VK_FORMAT_R8_UNORM;
    desc.extent = {image->width, image->height};
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    m_image = m_device.createImage(desc);
    if (!m_image || !m_device.uploadImage(m_image, std::as_bytes(std::span(image->grey)))) {
        m_image = gpu::Image{};
        m_uploaded = image; // tried: not again every frame
        error = "could not upload the stencil image";
        return false;
    }
    const VkDescriptorImageInfo imageInfo{m_sampler, m_image.view(),
                                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write = {};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = m_set;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &imageInfo;
    m_device.vk().vkUpdateDescriptorSets(m_device.handle(), 1, &write, 0, nullptr);
    m_uploaded = image;
    return true;
}

void StencilOverlayPass::record(VkCommandBuffer commands, const StencilOverlay& overlay) const {
    if (!overlay.visible || overlay.image == nullptr || overlay.image != m_uploaded || !m_image) {
        return;
    }
    const gpu::DeviceFunctions& vk = m_device.vk();
    const OverlayPush push{{overlay.centre[0], overlay.centre[1], 0.0f, 0.0f},
                           {overlay.axisU[0], overlay.axisU[1], overlay.axisV[0], overlay.axisV[1]},
                           {overlay.tile ? 1.0f : 0.0f, overlay.invert ? 1.0f : 0.0f, overlay.alpha, 0.0f}};
    vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline.handle());
    vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline.layout(), 0, 1, &m_set,
                               0, nullptr);
    vk.vkCmdPushConstants(commands, m_pipeline.layout(),
                          VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
    vk.vkCmdDraw(commands, 3, 1, 0, 0);
}

} // namespace cumadh::render
