#include "gpu/timestamps.h"

#include "gpu/device.h"

namespace cumadh::gpu {

std::unique_ptr<TimestampQueries> TimestampQueries::create(Device& device, uint32_t slotCount,
                                                           std::string& error) {
    const uint32_t validBits = device.timestampValidBits();
    if (validBits == 0 || !device.properties().limits.timestampComputeAndGraphics) {
        error = "the GPU queue cannot write timestamps";
        return nullptr;
    }
    std::unique_ptr<TimestampQueries> queries(new TimestampQueries(device));
    VkQueryPoolCreateInfo info = {};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = slotCount * 2;
    if (device.vk().vkCreateQueryPool(device.handle(), &info, nullptr, &queries->m_pool) != VK_SUCCESS) {
        error = "could not create a timestamp query pool";
        return nullptr;
    }
    queries->m_nanosecondsPerTick = static_cast<double>(device.properties().limits.timestampPeriod);
    queries->m_mask = validBits >= 64 ? ~0ull : (1ull << validBits) - 1;
    queries->m_written.assign(slotCount, false);
    return queries;
}

TimestampQueries::~TimestampQueries() {
    if (m_pool != VK_NULL_HANDLE) {
        m_device.vk().vkDestroyQueryPool(m_device.handle(), m_pool, nullptr);
    }
}

void TimestampQueries::begin(VkCommandBuffer commands, uint32_t slot) {
    const DeviceFunctions& vk = m_device.vk();
    vk.vkCmdResetQueryPool(commands, m_pool, slot * 2, 2);
    vk.vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, m_pool, slot * 2);
}

void TimestampQueries::end(VkCommandBuffer commands, uint32_t slot) {
    m_device.vk().vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, m_pool, slot * 2 + 1);
    m_written[slot] = true;
}

std::optional<double> TimestampQueries::read(uint32_t slot) const {
    if (slot >= m_written.size() || !m_written[slot]) {
        return std::nullopt;
    }
    // Per query: the timestamp, then its availability (non-zero once written).
    uint64_t values[4] = {};
    const VkResult result = m_device.vk().vkGetQueryPoolResults(
        m_device.handle(), m_pool, slot * 2, 2, sizeof(values), values, 2 * sizeof(uint64_t),
        VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if ((result != VK_SUCCESS && result != VK_NOT_READY) || values[1] == 0 || values[3] == 0) {
        return std::nullopt;
    }
    const uint64_t ticks = ((values[2] & m_mask) - (values[0] & m_mask)) & m_mask;
    return static_cast<double>(ticks) * m_nanosecondsPerTick / 1.0e6;
}

} // namespace cumadh::gpu
