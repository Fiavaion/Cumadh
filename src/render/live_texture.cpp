#include "render/live_texture.h"

#include "gpu/barrier.h"
#include "gpu/device.h"

#include <spdlog/spdlog.h>

#include <cstring>
#include <tuple>

namespace cumadh::render {
namespace {

// Copy offsets in the staging buffer: a multiple of every texel size (4 and 8 bytes) and
// of the 4 bytes vkCmdCopyBufferToImage asks.
constexpr std::size_t kRegionAlignment = 16;

std::size_t aligned(std::size_t bytes) {
    return (bytes + kRegionAlignment - 1) / kRegionAlignment * kRegionAlignment;
}

VkFormat vulkanFormatOf(TexelFormat format) {
    switch (format) {
    case TexelFormat::Rgba8Srgb: return VK_FORMAT_R8G8B8A8_SRGB;
    case TexelFormat::Rgba8Unorm: return VK_FORMAT_R8G8B8A8_UNORM;
    case TexelFormat::Rgba16Float: return VK_FORMAT_R16G16B16A16_SFLOAT;
    }
    return VK_FORMAT_R8G8B8A8_UNORM;
}

constexpr VkPipelineStageFlags2 kShaderStages =
    VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;

} // namespace

std::shared_ptr<const gpu::Image> LiveTextureStore::image(const std::shared_ptr<const LiveTexture>& texture,
                                                          std::string& error) {
    if (!texture) {
        return nullptr;
    }
    if (const auto it = m_images.find(texture.get()); it != m_images.end()) {
        if (it->second.source.lock() == texture) {
            return it->second.image;
        }
        m_images.erase(it); // a gone texture's address, now another texture's
    }
    gpu::ImageDesc desc;
    desc.format = vulkanFormatOf(texture->format);
    desc.extent = {static_cast<uint32_t>(texture->side), static_cast<uint32_t>(texture->side)};
    desc.usage =
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    desc.mipLevels = static_cast<uint32_t>(mipLevelCount(texture->side, texture->side));
    auto made = std::make_shared<gpu::Image>(m_device.createImage(desc));
    if (!*made) {
        error = "not enough GPU memory for a " + std::to_string(texture->side) + " x " +
                std::to_string(texture->side) + " paint texture";
        return nullptr;
    }
    const gpu::DeviceFunctions& vk = m_device.vk();
    const bool cleared = m_device.submitAndWait([&](VkCommandBuffer commands) {
        gpu::ImageTransition toTransfer{made->handle(),
                                        VK_IMAGE_ASPECT_COLOR_BIT,
                                        VK_IMAGE_LAYOUT_UNDEFINED,
                                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        VK_PIPELINE_STAGE_2_NONE,
                                        VK_ACCESS_2_NONE,
                                        VK_PIPELINE_STAGE_2_CLEAR_BIT,
                                        VK_ACCESS_2_TRANSFER_WRITE_BIT};
        toTransfer.levelCount = desc.mipLevels;
        gpu::transitionImage(vk, commands, toTransfer);
        const VkClearColorValue zero{};
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, desc.mipLevels, 0, 1};
        vk.vkCmdClearColorImage(commands, made->handle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zero, 1,
                                &all);
        gpu::ImageTransition toShader{made->handle(),
                                      VK_IMAGE_ASPECT_COLOR_BIT,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                      VK_PIPELINE_STAGE_2_CLEAR_BIT,
                                      VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                      kShaderStages,
                                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
        toShader.levelCount = desc.mipLevels;
        gpu::transitionImage(vk, commands, toShader);
    });
    if (!cleared) {
        error = "a paint texture could not be cleared";
        return nullptr;
    }
    m_images[texture.get()] = Entry{texture, made};
    return made;
}

void LiveTextureStore::collect() {
    std::erase_if(m_images, [](const auto& entry) { return entry.second.source.expired(); });
}

std::size_t LiveTextureStore::stagingBytes(std::span<const TexturePatch* const> patches) {
    std::size_t bytes = 0;
    for (const TexturePatch* patch : patches) {
        for (const TextureRegion& region : patch->regions) {
            bytes += aligned(region.bytes.size());
        }
    }
    return bytes;
}

bool LiveTextureStore::record(VkCommandBuffer commands, const gpu::Buffer& staging,
                              std::span<const TexturePatch* const> patches) const {
    // Per image, the newest bytes of every region (level, x, y): regions of one texture lie
    // on a fixed grid (blocks per level, pyramid texels), so equal keys are the same texels.
    struct Newest {
        const TextureRegion* region = nullptr;
    };
    std::map<const LiveTexture*, std::map<std::tuple<int, int, int>, Newest>> perImage;
    for (const TexturePatch* patch : patches) {
        const std::shared_ptr<const LiveTexture> texture = patch->texture.lock();
        if (!texture || !has(texture.get())) {
            continue;
        }
        auto& regions = perImage[texture.get()];
        for (const TextureRegion& region : patch->regions) {
            regions[{region.level, region.y, region.x}].region = &region;
        }
    }
    if (perImage.empty()) {
        return true;
    }
    std::size_t total = 0;
    for (const auto& [texture, regions] : perImage) {
        for (const auto& [key, newest] : regions) {
            total += aligned(newest.region->bytes.size());
        }
    }
    if (!staging || staging.mapped() == nullptr || total > staging.size()) {
        spdlog::error("Paint texture update: {} bytes do not fit the staging buffer", total);
        return false;
    }
    const gpu::DeviceFunctions& vk = m_device.vk();
    std::size_t used = 0;
    std::vector<VkBufferImageCopy> copies;
    for (const auto& [texture, regions] : perImage) {
        const gpu::Image& image = *m_images.at(texture).image;
        copies.clear();
        for (const auto& [key, newest] : regions) {
            const TextureRegion& region = *newest.region;
            std::memcpy(staging.mapped() + used, region.bytes.data(), region.bytes.size());
            VkBufferImageCopy copy = {};
            copy.bufferOffset = used;
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, static_cast<uint32_t>(region.level), 0, 1};
            copy.imageOffset = {region.x, region.y, 0};
            copy.imageExtent = {static_cast<uint32_t>(region.width), static_cast<uint32_t>(region.height), 1};
            copies.push_back(copy);
            used += aligned(region.bytes.size());
        }
        // Frames in flight may still sample the image: the copies wait for their shaders
        // (write after read: an execution dependency), the layout change keeps the texels.
        gpu::ImageTransition toTransfer{image.handle(),
                                        VK_IMAGE_ASPECT_COLOR_BIT,
                                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        kShaderStages,
                                        VK_ACCESS_2_NONE,
                                        VK_PIPELINE_STAGE_2_COPY_BIT,
                                        VK_ACCESS_2_TRANSFER_WRITE_BIT};
        toTransfer.levelCount = image.desc().mipLevels;
        gpu::transitionImage(vk, commands, toTransfer);
        vk.vkCmdCopyBufferToImage(commands, staging.handle(), image.handle(),
                                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t>(copies.size()),
                                  copies.data());
        gpu::ImageTransition toShader{image.handle(),
                                      VK_IMAGE_ASPECT_COLOR_BIT,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                      VK_PIPELINE_STAGE_2_COPY_BIT,
                                      VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                      kShaderStages,
                                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
        toShader.levelCount = image.desc().mipLevels;
        gpu::transitionImage(vk, commands, toShader);
    }
    staging.flush();
    return true;
}

bool LiveTextureStore::read(const LiveTexture* texture, int level, int x, int y, int width, int height,
                            std::vector<std::byte>& out, std::string& error) {
    const auto it = m_images.find(texture);
    if (it == m_images.end() || it->second.source.expired()) {
        error = "the paint texture is not on the GPU";
        return false;
    }
    const gpu::Image& image = *it->second.image;
    const std::size_t bytes = static_cast<std::size_t>(width) * height * texelBytes(texture->format);
    const gpu::Buffer buffer =
        m_device.createBuffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, gpu::MemoryUsage::Readback);
    if (!buffer) {
        error = "no memory to read the paint texture back";
        return false;
    }
    const gpu::DeviceFunctions& vk = m_device.vk();
    const bool ok = m_device.submitAndWait([&](VkCommandBuffer commands) {
        gpu::ImageTransition toSource{image.handle(),
                                      VK_IMAGE_ASPECT_COLOR_BIT,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                      kShaderStages | VK_PIPELINE_STAGE_2_COPY_BIT,
                                      VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                      VK_PIPELINE_STAGE_2_COPY_BIT,
                                      VK_ACCESS_2_TRANSFER_READ_BIT};
        toSource.levelCount = image.desc().mipLevels;
        gpu::transitionImage(vk, commands, toSource);
        VkBufferImageCopy copy = {};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, static_cast<uint32_t>(level), 0, 1};
        copy.imageOffset = {x, y, 0};
        copy.imageExtent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
        vk.vkCmdCopyImageToBuffer(commands, image.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                  buffer.handle(), 1, &copy);
        gpu::ImageTransition toShader{image.handle(),
                                      VK_IMAGE_ASPECT_COLOR_BIT,
                                      VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                      VK_PIPELINE_STAGE_2_COPY_BIT,
                                      VK_ACCESS_2_NONE,
                                      kShaderStages,
                                      VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
        toShader.levelCount = image.desc().mipLevels;
        gpu::transitionImage(vk, commands, toShader);
    });
    if (!ok) {
        error = "the paint texture read-back failed";
        return false;
    }
    buffer.invalidate();
    out.assign(buffer.mapped(), buffer.mapped() + bytes);
    return true;
}

} // namespace cumadh::render
