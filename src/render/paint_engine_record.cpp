// PaintEngine::record: one GpuWork into its slot's command buffer (paint_engine.h; ADR-023).

#include "gpu/barrier.h"
#include "gpu/device.h"
#include "gpu/timestamps.h"
#include "paint/gpu_tile_cache.h"
#include "render/paint_engine_internal.h"
#include "render/texture_data.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <set>
#include <utility>

namespace cumadh::render {
namespace {

using paint::kGpuNone;

constexpr uint32_t kBlockTexels = 5461; // 64 x 64 + 32 x 32 + ... + 1 x 1
constexpr auto kMaskBytes = static_cast<uint32_t>(paint::kMaskTileBytes);
constexpr VkBufferUsageFlags kStorage =
    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;

constexpr VkPipelineStageFlags2 kSampling =
    VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
constexpr VkPipelineStageFlags2 kCompute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
constexpr VkPipelineStageFlags2 kTransfer = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
constexpr VkAccessFlags2 kShaderAccess =
    VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
constexpr VkAccessFlags2 kTransferAccess = VK_ACCESS_2_TRANSFER_READ_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT;

uint32_t displayFormatCode(TexelFormat format) {
    switch (format) {
    case TexelFormat::Rgba8Srgb: return 0;
    case TexelFormat::Rgba8Unorm: return 1;
    case TexelFormat::Rgba16Float: return 2;
    }
    return 1;
}

// Words of a UDIM tile's pyramid: 4 floats for each block value and each texel above.
uint32_t pyramidWords(uint32_t blocksPerSide) {
    uint32_t words = 0;
    for (uint32_t n = blocksPerSide;; n /= 2) {
        words += n * n * 4;
        if (n == 1) {
            break;
        }
    }
    return words;
}

// The first word of pyramid level `level` (0: the blocks).
uint32_t pyramidLevelWord(uint32_t firstWord, uint32_t blocksPerSide, uint32_t level) {
    uint32_t word = firstWord;
    uint32_t n = blocksPerSide;
    for (uint32_t k = 0; k < level; ++k) {
        word += n * n * 4;
        n = std::max(1u, n / 2);
    }
    return word;
}

struct Push {
    uint32_t header = 0;
    uint32_t count = 0;
};

} // namespace

bool PaintEngine::record(PaintJob& job, Slot& slot, Channel& channel, std::string& error,
                         paint::GpuReadback::Failure& kind) {
    using namespace paint::gpu_layout;
    const gpu::DeviceFunctions& vk = m_device.vk();
    const VkCommandBuffer commands = slot.commands;
    paint::GpuWork& work = job.work;
    const std::size_t tileBytes = channel.tileBytes;

    // Everything earlier on the queue (paint jobs, frames that sample the textures) has
    // finished with what this job writes, and its writes are visible.
    gpu::memoryBarrier(vk, commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                       VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                       VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    slot.dabs = work.dabs;
    if (m_timer) {
        m_timer->begin(commands, slot.index);
        slot.timed = true;
    }

    // 1. The pools, reserved in the ledger by the channel's tile cache (gpu_budget.h): a work
    // can only ask for more than one pool may hold if it was not built against this engine's
    // ledger.
    const VkDeviceSize poolBytes = VkDeviceSize{work.poolSlots} * tileBytes;
    const VkDeviceSize maskBytes = VkDeviceSize{work.maskSlots} * kMaskBytes;
    if (poolBytes > m_info.poolBytes || maskBytes > m_info.poolBytes) {
        error = "the paint needs more GPU memory than its budget (" +
                std::to_string(m_info.budgetBytes >> 20) + " MB)";
        kind = paint::GpuReadback::Failure::Budget;
        return false;
    }
    if ((poolBytes > 0 &&
         !ensureBuffer(channel.pool, poolBytes, kStorage, gpu::MemoryUsage::GpuOnly, slot, true, commands)) ||
        (maskBytes > 0 && !ensureBuffer(channel.masks, maskBytes, kStorage, gpu::MemoryUsage::GpuOnly, slot,
                                        true, commands))) {
        error = "not enough GPU memory for the paint pools";
        return false;
    }

    // 2. The textures shown, their images and pyramids.
    struct Shown {
        std::shared_ptr<const LiveTexture> texture;
        std::shared_ptr<const gpu::Image> image;
        Pyramid pyramid;
        std::set<std::pair<uint32_t, uint32_t>> blocks;
        std::vector<VkBufferImageCopy> regions;
    };
    std::map<int, Shown> shown;
    TexelFormat displayFormat = TexelFormat::Rgba8Unorm;
    bool zeroNewPyramid = false;
    const uint32_t oldPyramidWords = channel.pyramidWords;
    for (const paint::GpuDisplayTile& tile : work.displays) {
        if (shown.count(tile.udim) != 0) {
            continue;
        }
        const auto texture = job.textures.find(tile.udim);
        if (texture == job.textures.end() || !texture->second) {
            continue;
        }
        Shown entry;
        entry.texture = texture->second;
        std::string imageError;
        entry.image = m_textures.image(entry.texture, imageError);
        if (!entry.image) {
            spdlog::warn("Paint is not shown in UDIM tile {}: {}", tile.udim, imageError);
            continue;
        }
        displayFormat = entry.texture->format;
        auto found = channel.pyramids.find(entry.texture.get());
        if (found == channel.pyramids.end() || found->second.texture.lock() != entry.texture) {
            Pyramid pyramid;
            pyramid.texture = entry.texture;
            pyramid.blocksPerSide = static_cast<uint32_t>(std::max(1, entry.texture->side / kTextureBlock));
            pyramid.firstWord = channel.pyramidWords;
            channel.pyramidWords += pyramidWords(pyramid.blocksPerSide);
            channel.pyramids[entry.texture.get()] = pyramid;
            zeroNewPyramid = true;
            found = channel.pyramids.find(entry.texture.get());
        }
        entry.pyramid = found->second;
        shown.emplace(tile.udim, std::move(entry));
    }
    // The pyramid's growth, reserved in the ledger first; refused, the new pyramids are
    // forgotten again.
    const uint64_t pyramidBytes = uint64_t{channel.pyramidWords} * 4;
    if (pyramidBytes > channel.pyramidReserved) {
        if (!m_info.ledger->reserve(pyramidBytes - channel.pyramidReserved)) {
            std::erase_if(channel.pyramids,
                          [&](const auto& entry) { return entry.second.firstWord >= oldPyramidWords; });
            channel.pyramidWords = oldPyramidWords;
            error = "the paint needs more GPU memory than its budget (" +
                    std::to_string(m_info.budgetBytes >> 20) + " MB)";
            kind = paint::GpuReadback::Failure::Budget;
            return false;
        }
        channel.pyramidReserved = pyramidBytes;
    }
    if (channel.pyramidWords > 0 &&
        !ensureBuffer(channel.pyramid, VkDeviceSize{channel.pyramidWords} * 4, kStorage,
                      gpu::MemoryUsage::GpuOnly, slot, true, commands)) {
        error = "not enough GPU memory for the paint display";
        return false;
    }

    // 3. The job's words after the tables: passes, composites, display and pyramid records.
    std::vector<uint32_t> words;
    const auto here = [&] { return static_cast<uint32_t>(kTableWords + words.size()); };
    std::vector<uint32_t> passBase;
    for (const paint::GpuPaintPass& pass : work.passes) {
        passBase.push_back(here());
        words.insert(words.end(), pass.words.begin(), pass.words.end());
    }
    const uint32_t layerBase = here();
    for (const paint::GpuLayerRef& layer : work.compositeLayers) {
        words.push_back(layer.slot);
        words.push_back(static_cast<uint32_t>(layer.blend));
        words.push_back(std::bit_cast<uint32_t>(layer.opacity));
    }
    const uint32_t compositeBase = here();
    for (const paint::GpuCompositeTile& tile : work.composites) {
        words.insert(words.end(), {tile.outSlot, layerBase + tile.firstLayer * 3, tile.layerCount, 0u});
    }
    const uint32_t texelWords = displayFormat == TexelFormat::Rgba16Float ? 2 : 1;
    uint32_t scratchWords = 0;
    const uint32_t displayBase = here();
    uint32_t displayCount = 0;
    for (const paint::GpuDisplayTile& tile : work.displays) {
        const auto it = shown.find(tile.udim);
        if (it == shown.end()) {
            continue;
        }
        Shown& entry = it->second;
        words.insert(words.end(), {tile.slot, static_cast<uint32_t>(tile.bx), static_cast<uint32_t>(tile.by),
                                   entry.pyramid.firstWord, entry.pyramid.blocksPerSide, scratchWords});
        ++displayCount;
        entry.blocks.emplace(static_cast<uint32_t>(tile.bx), static_cast<uint32_t>(tile.by));
        uint32_t at = scratchWords;
        for (uint32_t level = 0, size = kTextureBlock; size >= 1; ++level, size /= 2) {
            VkBufferImageCopy copy = {};
            copy.bufferOffset = VkDeviceSize{at} * 4;
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
            copy.imageOffset = {static_cast<int32_t>(static_cast<uint32_t>(tile.bx) * size),
                                static_cast<int32_t>(static_cast<uint32_t>(tile.by) * size), 0};
            copy.imageExtent = {size, size, 1};
            entry.regions.push_back(copy);
            at += size * size * texelWords;
            if (size == 1) {
                break;
            }
        }
        scratchWords += kBlockTexels * texelWords;
    }
    // Levels above the blocks: the parents of the blocks shown, level by level.
    struct Level {
        uint32_t base = 0;
        uint32_t count = 0;
    };
    std::vector<Level> levels;
    constexpr uint32_t kBlockTopLevel = 6; // a 64 x 64 block's 1 x 1 level
    std::map<int, std::set<std::pair<uint32_t, uint32_t>>> dirty;
    for (const auto& [udim, entry] : shown) {
        dirty[udim] = entry.blocks;
    }
    for (uint32_t level = 1;; ++level) {
        Level records{here(), 0};
        bool any = false;
        for (auto& [udim, cells] : dirty) {
            Shown& entry = shown.at(udim);
            const uint32_t n = entry.pyramid.blocksPerSide;
            const uint32_t below = std::max(1u, n >> (level - 1));
            if (below == 1) {
                cells.clear(); // this UDIM tile's pyramid is complete
                continue;
            }
            std::set<std::pair<uint32_t, uint32_t>> parents;
            for (const auto& [x, y] : cells) {
                parents.emplace(x / 2, y / 2);
            }
            const uint32_t width = below / 2;
            for (const auto& [x, y] : parents) {
                words.insert(words.end(), {pyramidLevelWord(entry.pyramid.firstWord, n, level - 1), below,
                                           pyramidLevelWord(entry.pyramid.firstWord, n, level), width, x, y,
                                           scratchWords});
                VkBufferImageCopy copy = {};
                copy.bufferOffset = VkDeviceSize{scratchWords} * 4;
                copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, kBlockTopLevel + level, 0, 1};
                copy.imageOffset = {static_cast<int32_t>(x), static_cast<int32_t>(y), 0};
                copy.imageExtent = {1, 1, 1};
                entry.regions.push_back(copy);
                scratchWords += texelWords;
                ++records.count;
                any = true;
            }
            cells.swap(parents);
        }
        if (!any) {
            break;
        }
        levels.push_back(records);
    }

    // 4. Images the passes sample.
    struct NewImage {
        const paint::GpuImage* image;
        gpu::Buffer* buffer;
    };
    std::vector<NewImage> newImages;
    const auto imageBuffer = [&](const std::shared_ptr<const paint::GpuImage>& image) -> const gpu::Buffer* {
        if (!image || image->texels.empty()) {
            return &m_dummy;
        }
        auto it = m_images.find(image.get());
        if (it == m_images.end() || it->second.source.lock() != image) {
            ImageBuffer made;
            made.source = image;
            made.buffer =
                m_device.createBuffer(image->texels.size() * 4, kStorage, gpu::MemoryUsage::GpuOnly);
            if (!made.buffer) {
                return nullptr;
            }
            m_images[image.get()] = std::move(made);
            it = m_images.find(image.get());
            newImages.push_back({image.get(), &it->second.buffer});
        }
        return &it->second.buffer;
    };
    const gpu::Buffer* stamp = imageBuffer(work.stampImage);
    const gpu::Buffer* stencil = imageBuffer(work.stencilImage);
    const gpu::Buffer* projection = imageBuffer(work.projectionImage);
    if (stamp == nullptr || stencil == nullptr || projection == nullptr) {
        error = "not enough GPU memory for the brush's images";
        return false;
    }

    // 5. Staging: the words, the uploads, the new images.
    VkDeviceSize stagingBytes = words.size() * 4 + work.uploadBytes.size();
    for (const NewImage& image : newImages) {
        stagingBytes += image.image->texels.size() * 4;
    }
    const VkDeviceSize jobBytes = (VkDeviceSize{kTableWords} + words.size()) * 4;
    const VkDeviceSize readbackBytes = work.readbackSlots.size() * tileBytes;
    if (!ensureBuffer(slot.staging, std::max<VkDeviceSize>(stagingBytes, 4), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      gpu::MemoryUsage::Upload, slot, false, commands) ||
        !ensureBuffer(slot.jobBuffer, jobBytes,
                      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                      gpu::MemoryUsage::GpuOnly, slot, false, commands) ||
        (scratchWords > 0 &&
         !ensureBuffer(slot.scratch, VkDeviceSize{scratchWords} * 4,
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       gpu::MemoryUsage::GpuOnly, slot, false, commands)) ||
        (readbackBytes > 0 && !ensureBuffer(slot.readback, readbackBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                            gpu::MemoryUsage::Readback, slot, false, commands))) {
        error = "not enough memory for a paint job";
        return false;
    }
    std::byte* mapped = slot.staging.mapped();
    VkDeviceSize used = 0;
    std::memcpy(mapped, words.data(), words.size() * 4);
    used += words.size() * 4;
    const VkDeviceSize uploadsAt = used;
    if (!work.uploadBytes.empty()) {
        std::memcpy(mapped + used, work.uploadBytes.data(), work.uploadBytes.size());
        used += work.uploadBytes.size();
    }
    std::vector<VkDeviceSize> imageAt;
    for (const NewImage& image : newImages) {
        imageAt.push_back(used);
        std::memcpy(mapped + used, image.image->texels.data(), image.image->texels.size() * 4);
        used += image.image->texels.size() * 4;
    }
    slot.staging.flush();

    // 6. Copies: tables and words into the job buffer, uploads into the pool, images.
    const VkBufferCopy tables{0, 0, VkDeviceSize{kTableWords} * 4};
    vk.vkCmdCopyBuffer(commands, m_tables.handle(), slot.jobBuffer.handle(), 1, &tables);
    if (!words.empty()) {
        const VkBufferCopy copy{0, VkDeviceSize{kTableWords} * 4, words.size() * 4};
        vk.vkCmdCopyBuffer(commands, slot.staging.handle(), slot.jobBuffer.handle(), 1, &copy);
    }
    if (!work.uploadSlots.empty()) {
        std::vector<VkBufferCopy> copies;
        for (std::size_t i = 0; i < work.uploadSlots.size(); ++i) {
            copies.push_back(
                {uploadsAt + i * tileBytes, VkDeviceSize{work.uploadSlots[i]} * tileBytes, tileBytes});
        }
        vk.vkCmdCopyBuffer(commands, slot.staging.handle(), channel.pool.handle(),
                           static_cast<uint32_t>(copies.size()), copies.data());
    }
    for (std::size_t i = 0; i < newImages.size(); ++i) {
        const VkBufferCopy copy{imageAt[i], 0, newImages[i].image->texels.size() * 4};
        vk.vkCmdCopyBuffer(commands, slot.staging.handle(), newImages[i].buffer->handle(), 1, &copy);
    }
    if (zeroNewPyramid) {
        vk.vkCmdFillBuffer(commands, channel.pyramid.handle(), VkDeviceSize{oldPyramidWords} * 4,
                           VkDeviceSize{channel.pyramidWords - oldPyramidWords} * 4, 0);
    }
    gpu::memoryBarrier(vk, commands, kTransfer, kTransferAccess, kTransfer, kTransferAccess);
    for (const uint32_t zero : work.zeroSlots) {
        vk.vkCmdFillBuffer(commands, channel.pool.handle(), VkDeviceSize{zero} * tileBytes, tileBytes, 0);
    }
    for (const uint32_t zero : work.zeroMasks) {
        vk.vkCmdFillBuffer(commands, channel.masks.handle(), VkDeviceSize{zero} * kMaskBytes, kMaskBytes, 0);
    }
    if (!work.copies.empty()) {
        std::vector<VkBufferCopy> copies;
        for (const auto& [from, to] : work.copies) {
            copies.push_back({VkDeviceSize{from} * tileBytes, VkDeviceSize{to} * tileBytes, tileBytes});
        }
        vk.vkCmdCopyBuffer(commands, channel.pool.handle(), channel.pool.handle(),
                           static_cast<uint32_t>(copies.size()), copies.data());
    }
    gpu::memoryBarrier(vk, commands, kTransfer, kTransferAccess, kCompute, kShaderAccess);

    // 7. The descriptor set (every pipeline shares its layout).
    const gpu::DeviceFunctions& f = vk;
    f.vkResetDescriptorPool(m_device.handle(), slot.descriptors, 0);
    VkDescriptorSetAllocateInfo allocate = {};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = slot.descriptors;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &m_setLayout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    if (f.vkAllocateDescriptorSets(m_device.handle(), &allocate, &set) != VK_SUCCESS) {
        error = "a paint descriptor set could not be allocated";
        return false;
    }
    const gpu::Buffer* bound[8] = {channel.pool ? &channel.pool : &m_dummy,
                                   &slot.jobBuffer,
                                   channel.masks ? &channel.masks : &m_dummy,
                                   scratchWords > 0 ? &slot.scratch : &m_dummy,
                                   channel.pyramid ? &channel.pyramid : &m_dummy,
                                   stamp,
                                   stencil,
                                   projection};
    VkDescriptorBufferInfo infos[8] = {};
    VkWriteDescriptorSet writes[8] = {};
    for (uint32_t i = 0; i < 8; ++i) {
        infos[i] = {bound[i]->handle(), 0, VK_WHOLE_SIZE};
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &infos[i];
    }
    f.vkUpdateDescriptorSets(m_device.handle(), 8, writes, 0, nullptr);

    // Two device limits no desktop GPU comes near (TD-084): each buffer is bound whole, and
    // each dispatch below has one group per tile, composite or block. Past either the job is
    // refused here, and the stroke goes on on the CPU as for any other GPU failure.
    const VkPhysicalDeviceLimits& limits = m_device.properties().limits;
    for (const gpu::Buffer* buffer : bound) {
        if (buffer->size() > limits.maxStorageBufferRange) {
            error = "a paint buffer is larger than the device binds";
            return false;
        }
    }
    uint32_t mostGroups = std::max(static_cast<uint32_t>(work.composites.size()), displayCount);
    for (const paint::GpuPaintPass& pass : work.passes) {
        mostGroups = std::max(mostGroups, pass.tileCount);
    }
    for (const Level& level : levels) {
        mostGroups = std::max(mostGroups, (level.count + 63) / 64);
    }
    if (mostGroups > limits.maxComputeWorkGroupCount[0]) {
        error = "a paint job has more tiles than the device runs in one pass";
        return false;
    }

    const paint::TextureFormat& format = channel.format;
    const uint32_t type = paint::gpuTypeCode(format.type);
    const auto channels = static_cast<uint32_t>(format.channels);
    const uint32_t srgb = format.colorSpace == ColorSpace::Srgb ? 1u : 0u;
    bool boundSet = false;
    const auto dispatch = [&](const gpu::Pipeline* pipeline, Push push, uint32_t groups) {
        vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->handle());
        if (!boundSet) {
            vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline->layout(), 0, 1,
                                       &set, 0, nullptr);
            boundSet = true;
        }
        vk.vkCmdPushConstants(commands, pipeline->layout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push),
                              &push);
        vk.vkCmdDispatch(commands, groups, 1, 1);
        gpu::memoryBarrier(vk, commands, kCompute, kShaderAccess, kCompute, kShaderAccess);
    };

    // 8. Paint passes, composites, display blocks, levels above.
    for (std::size_t i = 0; i < work.passes.size(); ++i) {
        const paint::GpuPaintPass& pass = work.passes[i];
        if (pass.tileCount == 0) {
            continue;
        }
        const gpu::Pipeline* paint =
            pipeline(kShaderPaint, {type, channels, srgb, static_cast<uint32_t>(pass.op),
                                    pass.batch ? 1u : 0u, pass.stamp ? 1u : 0u, pass.stencil ? 1u : 0u});
        if (paint == nullptr) {
            error = "a paint shader could not be built";
            return false;
        }
        dispatch(paint, {passBase[i], 0}, pass.tileCount);
    }
    if (!work.composites.empty()) {
        const gpu::Pipeline* composite = pipeline(kShaderComposite, {type, channels, srgb});
        if (composite == nullptr) {
            error = "a paint shader could not be built";
            return false;
        }
        dispatch(composite, {compositeBase, 0}, static_cast<uint32_t>(work.composites.size()));
    }
    if (displayCount > 0) {
        const uint32_t display = displayFormatCode(displayFormat);
        const uint32_t decode = job.decodeSrgb && srgb != 0 ? 1u : 0u;
        const gpu::Pipeline* blocks =
            pipeline(kShaderDisplay, {type, channels, srgb, 0, 0, 0, 0, display, decode});
        const gpu::Pipeline* above = pipeline(kShaderPyramid, {type, channels, srgb, 0, 0, 0, 0, display});
        if (blocks == nullptr || above == nullptr) {
            error = "a paint shader could not be built";
            return false;
        }
        dispatch(blocks, {displayBase, 0}, displayCount);
        for (const Level& level : levels) {
            dispatch(above, {level.base, level.count}, (level.count + 63) / 64);
        }
        // Into the images: earlier frames' sampling has finished (the first barrier); the
        // copies wait for the shaders above, then the images go back to being sampled.
        gpu::memoryBarrier(vk, commands, kCompute, kShaderAccess, kTransfer, VK_ACCESS_2_TRANSFER_READ_BIT);
        for (auto& [udim, entry] : shown) {
            const gpu::Image& image = *entry.image;
            gpu::ImageTransition toTransfer{image.handle(),
                                            VK_IMAGE_ASPECT_COLOR_BIT,
                                            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                            kSampling,
                                            VK_ACCESS_2_NONE,
                                            VK_PIPELINE_STAGE_2_COPY_BIT,
                                            VK_ACCESS_2_TRANSFER_WRITE_BIT};
            toTransfer.levelCount = image.desc().mipLevels;
            gpu::transitionImage(vk, commands, toTransfer);
            vk.vkCmdCopyBufferToImage(commands, slot.scratch.handle(), image.handle(),
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                      static_cast<uint32_t>(entry.regions.size()), entry.regions.data());
            gpu::ImageTransition toShader{image.handle(),
                                          VK_IMAGE_ASPECT_COLOR_BIT,
                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                          VK_PIPELINE_STAGE_2_COPY_BIT,
                                          VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                          kSampling,
                                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT};
            toShader.levelCount = image.desc().mipLevels;
            gpu::transitionImage(vk, commands, toShader);
        }
    }

    // 9. The readback.
    if (!work.readbackSlots.empty()) {
        gpu::memoryBarrier(vk, commands, kCompute | kTransfer, kShaderAccess | kTransferAccess, kTransfer,
                           VK_ACCESS_2_TRANSFER_READ_BIT);
        std::vector<VkBufferCopy> copies;
        for (std::size_t i = 0; i < work.readbackSlots.size(); ++i) {
            copies.push_back({VkDeviceSize{work.readbackSlots[i]} * tileBytes, i * tileBytes, tileBytes});
        }
        vk.vkCmdCopyBuffer(commands, channel.pool.handle(), slot.readback.handle(),
                           static_cast<uint32_t>(copies.size()), copies.data());
        gpu::memoryBarrier(vk, commands, kTransfer, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                           VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
    }
    // Whatever samples the textures next, and the next job, see all of it.
    gpu::memoryBarrier(vk, commands, kCompute | kTransfer, kShaderAccess | kTransferAccess,
                       VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT);
    if (m_timer) {
        m_timer->end(commands, slot.index);
    }
    return true;
}

} // namespace cumadh::render
