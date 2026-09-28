#pragma once

// GPU timestamps around ranges of recorded commands: how long the GPU itself spent on
// a frame, independent of presentation and vsync (the viewport benchmark,
// `cre --bench-render`).
//
// A pool of `slotCount` slots, each a pair of timestamp queries. Use one slot per frame in
// flight: begin() and end() bracket the frame's commands, and once that frame's
// fence has signalled, read() returns the time between them.

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace cre::gpu {

class Device;

class TimestampQueries {
  public:
    // nullptr, with `error` set, if the device's queue cannot write timestamps.
    static std::unique_ptr<TimestampQueries> create(Device& device, uint32_t slotCount, std::string& error);
    ~TimestampQueries();

    TimestampQueries(const TimestampQueries&) = delete;
    TimestampQueries& operator=(const TimestampQueries&) = delete;

    uint32_t slotCount() const { return static_cast<uint32_t>(m_written.size()); }

    // Records a reset of the slot and its start timestamp. Outside any rendering scope.
    void begin(VkCommandBuffer commands, uint32_t slot);
    // Records the end timestamp, after all of the slot's commands.
    void end(VkCommandBuffer commands, uint32_t slot);

    // Milliseconds from begin to end, if both have executed; nullopt if the slot was
    // never written or its commands have not finished. Does not wait.
    std::optional<double> read(uint32_t slot) const;

  private:
    explicit TimestampQueries(Device& device) : m_device(device) {}

    Device& m_device;
    VkQueryPool m_pool = VK_NULL_HANDLE;
    double m_nanosecondsPerTick = 1.0;
    uint64_t m_mask = ~0ull;
    std::vector<bool> m_written;
};

} // namespace cre::gpu
