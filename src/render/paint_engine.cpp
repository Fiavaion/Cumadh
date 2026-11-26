#include "render/paint_engine.h"

#include "gpu/device.h"
#include "gpu/timestamps.h"
#include "paint/texture_format.h"
#include "render/paint_engine_internal.h"
#include "render/shader_code.h"
#include "render/texture_data.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <limits>

namespace cumadh::render {
namespace {

constexpr uint32_t kSlots = 3;
constexpr uint32_t kBindings = 8;
constexpr uint64_t kFenceTimeoutNs = 5'000'000'000ull; // a job that takes longer: the device is gone
constexpr VkDeviceSize kTwoGiB = VkDeviceSize{2} << 30;

std::vector<uint32_t> makeTables() {
    using namespace paint::gpu_layout;
    std::vector<uint32_t> t(kTableWords, 0);
    const auto put = [&](uint32_t at, float value) { t[at] = std::bit_cast<uint32_t>(value); };
    for (uint32_t code = 0; code < 256; ++code) {
        put(kSrgbPaint + code, paint::srgbCodeToLinear(static_cast<uint8_t>(code)));
        put(kUnorm8 + code, static_cast<float>(code) / 255.0f);
        put(kSrgbDisplay + code, displaySrgbDecodeTable()[code]);
    }
    for (std::size_t k = 0; k < 255; ++k) {
        put(kThresholdsPaint + static_cast<uint32_t>(k), paint::detail::kSrgb.thresholds[k]);
        put(kThresholdsDisplay + static_cast<uint32_t>(k), displaySrgbThresholds()[k]);
    }
    for (uint32_t code = 0; code < 65536; ++code) {
        put(kUnorm16 + code, static_cast<float>(code) / 65535.0f);
    }
    return t;
}

} // namespace

PaintJob::~PaintJob() {
    if (work.readback) {
        work.readback->fail("the paint job was dropped (the viewport is not rendering)");
    }
}

PaintEngine::PaintEngine(gpu::Device& device, LiveTextureStore& textures)
    : m_device(device), m_textures(textures) {}

PaintEngine::~PaintEngine() {
    waitIdle();
    const gpu::DeviceFunctions& vk = m_device.vk();
    const VkDevice device = m_device.handle();
    for (const std::unique_ptr<Slot>& slot : m_slots) {
        if (slot->descriptors != VK_NULL_HANDLE) {
            vk.vkDestroyDescriptorPool(device, slot->descriptors, nullptr);
        }
        if (slot->fence != VK_NULL_HANDLE) {
            vk.vkDestroyFence(device, slot->fence, nullptr);
        }
        if (slot->pool != VK_NULL_HANDLE) {
            vk.vkDestroyCommandPool(device, slot->pool, nullptr);
        }
    }
    m_pipelines.clear();
    if (m_setLayout != VK_NULL_HANDLE) {
        vk.vkDestroyDescriptorSetLayout(device, m_setLayout, nullptr);
    }
}

std::unique_ptr<PaintEngine> PaintEngine::create(gpu::Device& device, LiveTextureStore& textures,
                                                 std::string& why, PaintBudgetOverride budget) {
    const VkPhysicalDeviceLimits& limits = device.properties().limits;
    if (limits.maxPerStageDescriptorStorageBuffers < kBindings ||
        limits.maxComputeWorkGroupInvocations < 256 || limits.maxComputeWorkGroupSize[0] < 256 ||
        limits.maxComputeSharedMemorySize < 16384 || limits.maxDescriptorSetStorageBuffers < kBindings) {
        why = "the GPU cannot run the paint shaders (it needs 8 storage buffers per stage, workgroups of 256 "
              "invocations and 16 KB of shared memory)";
        return nullptr;
    }
    std::unique_ptr<PaintEngine> engine(new PaintEngine(device, textures));
    if (!engine->init(why, budget)) {
        return nullptr;
    }
    return engine;
}

bool PaintEngine::init(std::string& why, PaintBudgetOverride budget) {
    const gpu::DeviceFunctions& vk = m_device.vk();
    const VkDevice device = m_device.handle();
    const VkPhysicalDeviceLimits& limits = m_device.properties().limits;
    m_info.budgetBytes = m_device.largestDeviceLocalHeap() / 2;
    if (budget.budgetBytes != 0) {
        m_info.budgetBytes = std::min(m_info.budgetBytes, budget.budgetBytes);
    }
    m_info.poolBytes =
        std::min({static_cast<VkDeviceSize>(limits.maxStorageBufferRange), kTwoGiB, m_info.budgetBytes});
    if (budget.poolBytes != 0) {
        m_info.poolBytes = std::min(m_info.poolBytes, budget.poolBytes);
    }
    m_info.ledger = std::make_shared<paint::GpuMemoryBudget>(m_info.budgetBytes, m_info.poolBytes);

    VkDescriptorSetLayoutBinding bindings[kBindings] = {};
    for (uint32_t i = 0; i < kBindings; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        bindings[i].descriptorCount = 1;
        bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    }
    VkDescriptorSetLayoutCreateInfo layoutInfo = {};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = kBindings;
    layoutInfo.pBindings = bindings;
    if (vk.vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &m_setLayout) != VK_SUCCESS) {
        why = "vkCreateDescriptorSetLayout failed";
        return false;
    }

    const std::vector<uint32_t> tables = makeTables();
    m_tables = m_device.createBuffer(tables.size() * 4,
                                     VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                     gpu::MemoryUsage::GpuOnly);
    m_dummy = m_device.createBuffer(16, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gpu::MemoryUsage::GpuOnly);
    if (!m_tables || !m_dummy ||
        !m_device.uploadBuffer(m_tables, 0, std::as_bytes(std::span<const uint32_t>(tables)))) {
        why = "no GPU memory for the paint tables";
        return false;
    }

    for (uint32_t i = 0; i < kSlots; ++i) {
        auto slot = std::make_unique<Slot>();
        slot->index = i;
        VkCommandPoolCreateInfo poolInfo = {};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = m_device.queueFamilyIndex();
        VkCommandBufferAllocateInfo bufferInfo = {};
        bufferInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        bufferInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        bufferInfo.commandBufferCount = 1;
        VkFenceCreateInfo fenceInfo = {};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kBindings};
        VkDescriptorPoolCreateInfo descriptorInfo = {};
        descriptorInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        descriptorInfo.maxSets = 1;
        descriptorInfo.poolSizeCount = 1;
        descriptorInfo.pPoolSizes = &size;
        bool ok = vk.vkCreateCommandPool(device, &poolInfo, nullptr, &slot->pool) == VK_SUCCESS;
        bufferInfo.commandPool = slot->pool;
        ok = ok && vk.vkAllocateCommandBuffers(device, &bufferInfo, &slot->commands) == VK_SUCCESS;
        ok = ok && vk.vkCreateFence(device, &fenceInfo, nullptr, &slot->fence) == VK_SUCCESS;
        ok = ok &&
             vk.vkCreateDescriptorPool(device, &descriptorInfo, nullptr, &slot->descriptors) == VK_SUCCESS;
        m_slots.push_back(std::move(slot));
        if (!ok) {
            why = "could not create the paint command buffers";
            return false;
        }
    }
    std::string timerError;
    m_timer = gpu::TimestampQueries::create(m_device, kSlots, timerError);
    if (!m_timer) {
        spdlog::info("GPU paint timing unavailable: {}", timerError);
    }
    // Every pipeline once now, so the first stroke does not wait for the driver's compiler.
    std::string error;
    for (uint32_t type = 0; type < 3; ++type) {
        for (const uint32_t channels : {2u, 4u}) {
            const uint32_t srgb = type == 0 && channels == 4 ? 1u : 0u;
            if (pipeline(kShaderPaint, {type, channels, srgb, 0, 1, 0, 0}) == nullptr ||
                pipeline(kShaderComposite, {type, channels, srgb}) == nullptr) {
                why = "the paint shaders could not be built";
                return false;
            }
        }
    }
    spdlog::info("GPU painting on: pools up to {} MB each, {} MB in all", m_info.poolBytes >> 20,
                 m_info.budgetBytes >> 20);
    return true;
}

const gpu::Pipeline* PaintEngine::pipeline(int shader, const std::vector<uint32_t>& constants) {
    std::vector<uint32_t> key = constants;
    key.insert(key.begin(), static_cast<uint32_t>(shader));
    if (const auto it = m_pipelines.find(key); it != m_pipelines.end()) {
        return &it->second;
    }
    gpu::ComputePipelineDesc desc;
    switch (shader) {
    case kShaderPaint: desc.shader = shaders::paintDabComp(); break;
    case kShaderComposite: desc.shader = shaders::paintCompositeComp(); break;
    case kShaderDisplay: desc.shader = shaders::paintDisplayComp(); break;
    default: desc.shader = shaders::paintPyramidComp(); break;
    }
    desc.constants = constants;
    desc.descriptorSetLayout = m_setLayout;
    desc.pushConstantBytes = 8;
    std::string error;
    gpu::Pipeline made = gpu::createComputePipeline(m_device, desc, error);
    if (!made) {
        spdlog::error("A paint shader could not be built: {}", error);
        return nullptr;
    }
    return &m_pipelines.emplace(std::move(key), std::move(made)).first->second;
}

bool PaintEngine::waitForSlot(Slot& slot) {
    const gpu::DeviceFunctions& vk = m_device.vk();
    if (slot.fence == VK_NULL_HANDLE) {
        return true; // init() failed before this slot had a fence: it never ran a job
    }
    if (vk.vkWaitForFences(m_device.handle(), 1, &slot.fence, VK_TRUE, kFenceTimeoutNs) != VK_SUCCESS) {
        if (slot.pending) {
            slot.pending->fail("the GPU did not finish a paint job");
            slot.pending.reset();
        }
        return false;
    }
    finished(slot);
    return true;
}

void PaintEngine::finished(Slot& slot) {
    double ms = -1.0;
    if (slot.timed && m_timer) {
        if (const std::optional<double> read = m_timer->read(slot.index)) {
            ms = *read;
            m_timings.push_back({*read, slot.dabs});
        }
    }
    slot.timed = false;
    slot.garbage.clear(); // buffers replaced by the slot's last job, which has finished
    if (slot.pending) {
        slot.readback.invalidate();
        std::vector<std::byte> out(slot.pendingBytes);
        if (slot.pendingBytes > 0) {
            std::memcpy(out.data(), slot.readback.mapped(), slot.pendingBytes);
        }
        slot.pending->setGpuMs(ms);
        slot.pending->complete(std::move(out));
        slot.pending.reset();
    }
}

void PaintEngine::poll() {
    // Oldest submission first, so readbacks complete in the order they were asked for.
    std::vector<Slot*> waiting;
    for (const std::unique_ptr<Slot>& slot : m_slots) {
        if (slot->pending || slot->timed) {
            waiting.push_back(slot.get());
        }
    }
    std::sort(waiting.begin(), waiting.end(),
              [](const Slot* a, const Slot* b) { return a->submission < b->submission; });
    for (Slot* slot : waiting) {
        if (m_device.vk().vkGetFenceStatus(m_device.handle(), slot->fence) != VK_SUCCESS) {
            break;
        }
        finished(*slot);
    }
}

void PaintEngine::waitIdle() {
    for (const std::unique_ptr<Slot>& slot : m_slots) {
        waitForSlot(*slot);
    }
}

std::vector<PaintEngine::Timing> PaintEngine::takeTimings() {
    poll();
    return std::exchange(m_timings, {});
}

void PaintEngine::collect() {
    // A channel or image whose owner let go (a stroke that fell back resets the tile cache)
    // may still be read by the last submissions: its buffers go only once those are done.
    const bool expired = std::any_of(m_channels.begin(), m_channels.end(),
                                     [](const auto& entry) { return entry.second->source.expired(); }) ||
                         std::any_of(m_images.begin(), m_images.end(),
                                     [](const auto& entry) { return entry.second.source.expired(); });
    if (expired) {
        waitIdle();
    }
    std::erase_if(m_channels, [](const auto& entry) { return entry.second->source.expired(); });
    std::erase_if(m_images, [](const auto& entry) { return entry.second.source.expired(); });
}

bool PaintEngine::ensureBuffer(gpu::Buffer& buffer, VkDeviceSize bytes, VkBufferUsageFlags usage,
                               gpu::MemoryUsage memory, Slot& slot, bool keepContents,
                               VkCommandBuffer commands) {
    if (buffer && buffer.size() >= bytes) {
        return true;
    }
    gpu::Buffer grown = m_device.createBuffer(bytes, usage, memory);
    if (!grown) {
        return false;
    }
    if (keepContents && buffer) {
        const VkBufferCopy copy{0, 0, buffer.size()};
        m_device.vk().vkCmdCopyBuffer(commands, buffer.handle(), grown.handle(), 1, &copy);
    }
    if (buffer) {
        slot.garbage.push_back(std::move(buffer)); // earlier jobs may still use it
    }
    buffer = std::move(grown);
    return true;
}

bool PaintEngine::run(PaintJob& job, std::string& error) {
    using Failure = paint::GpuReadback::Failure;
    Channel* refusing = nullptr; // the channel whose later works a refusal stops
    const auto refuse = [&](std::string why, Failure kind = Failure::Lost) {
        error = std::move(why);
        if (job.work.readback) {
            job.work.readback->fail(error, kind);
        }
        if (refusing != nullptr && !refusing->refused) {
            refusing->refused = true;
            refusing->refusedWhy = error;
            refusing->refusedKind = kind;
        }
        return false;
    };
    paint::GpuWork& work = job.work;
    if (!work.channel) {
        return refuse("a paint job without a channel");
    }
    collect();
    auto found = m_channels.find(work.channel.get());
    if (found == m_channels.end()) {
        if (!work.fresh) {
            return refuse("the paint is not on this GPU any more (the viewport started again)");
        }
        auto channel = std::make_unique<Channel>();
        channel->source = work.channel;
        channel->format = work.channel->format;
        channel->tileBytes = paint::tileByteSize(work.channel->format);
        channel->ledger = m_info.ledger;
        found = m_channels.emplace(work.channel.get(), std::move(channel)).first;
    }
    Channel& channel = *found->second;
    if (channel.refused) {
        if (!work.fresh) {
            return refuse("an earlier paint job was not run: " + channel.refusedWhy, channel.refusedKind);
        }
        channel.refused = false; // the cache started again: nothing builds on the lost work
    }
    refusing = &channel;
    poll(); // earlier jobs' readbacks, as soon as they are back
    Slot& slot = *m_slots[m_nextSlot];
    m_nextSlot = (m_nextSlot + 1) % m_slots.size();
    if (!waitForSlot(slot) || slot.fence == VK_NULL_HANDLE) { // no fence: it could not be remade
        return refuse("the GPU stopped answering");
    }
    const gpu::DeviceFunctions& vk = m_device.vk();
    vk.vkResetCommandBuffer(slot.commands, 0);
    VkCommandBufferBeginInfo beginInfo = {};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vk.vkBeginCommandBuffer(slot.commands, &beginInfo);
    std::string why;
    Failure kind = Failure::Lost;
    const bool recorded = record(job, slot, channel, why, kind);
    vk.vkEndCommandBuffer(slot.commands);
    if (!recorded) {
        return refuse(why, kind);
    }
    VkSubmitInfo submit = {};
    submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &slot.commands;
    vk.vkResetFences(m_device.handle(), 1, &slot.fence);
    if (vk.vkQueueSubmit(m_device.queue(), 1, &submit, slot.fence) != VK_SUCCESS) {
        // Nothing will signal the fence that was just reset: without a new, signaled one
        // every later wait on this slot would run out its timeout.
        VkFenceCreateInfo fenceInfo = {};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vk.vkDestroyFence(m_device.handle(), slot.fence, nullptr);
        slot.fence = VK_NULL_HANDLE;
        vk.vkCreateFence(m_device.handle(), &fenceInfo, nullptr, &slot.fence);
        return refuse("a paint job could not be submitted");
    }
    slot.submission = ++m_submissions;
    if (!work.readback) {
        return true;
    }
    slot.pending = std::move(work.readback);
    slot.pendingBytes = work.readbackSlots.size() * channel.tileBytes;
    if (work.readbackAsync) {
        return true; // completed by a later poll(), once the GPU is done
    }
    // Waited for: this one and every earlier one, oldest first.
    if (vk.vkWaitForFences(m_device.handle(), 1, &slot.fence, VK_TRUE, kFenceTimeoutNs) != VK_SUCCESS) {
        slot.pending->fail("the GPU did not finish a paint job");
        slot.pending.reset();
        error = "the GPU did not finish a paint job";
        return false;
    }
    poll();
    return true;
}

} // namespace cumadh::render
