#include "paint/gpu_work.h"

namespace cumadh::paint {

uint32_t gpuTypeCode(PixelType type) {
    switch (type) {
    case PixelType::UInt8: return 0;
    case PixelType::UInt16: return 1;
    case PixelType::Float32: return 2;
    }
    return 0;
}

std::size_t tileByteSize(const TextureFormat& format) {
    std::size_t sample = 1;
    switch (format.type) {
    case PixelType::UInt8: sample = 1; break;
    case PixelType::UInt16: sample = 2; break;
    case PixelType::Float32: sample = 4; break;
    }
    return static_cast<std::size_t>(kTileTexels) * static_cast<std::size_t>(format.channels) * sample;
}

void GpuReadback::complete(std::vector<std::byte> bytes) {
    {
        const std::lock_guard lock(m_mutex);
        if (m_state != State::Pending) {
            return;
        }
        m_bytes = std::move(bytes);
        m_state = State::Done;
    }
    m_changed.notify_all();
}

void GpuReadback::fail(std::string why, Failure kind) {
    {
        const std::lock_guard lock(m_mutex);
        if (m_state != State::Pending) {
            return;
        }
        m_error = std::move(why);
        m_failure = kind;
        m_state = State::Failed;
    }
    m_changed.notify_all();
}

GpuReadback::State GpuReadback::wait(std::chrono::milliseconds timeout) {
    std::unique_lock lock(m_mutex);
    m_changed.wait_for(lock, timeout, [this] { return m_state != State::Pending; });
    return m_state;
}

GpuReadback::State GpuReadback::state() const {
    const std::lock_guard lock(m_mutex);
    return m_state;
}

GpuReadback::Failure GpuReadback::failure() const {
    const std::lock_guard lock(m_mutex);
    return m_failure;
}

std::string GpuReadback::error() const {
    const std::lock_guard lock(m_mutex);
    return m_error;
}

} // namespace cumadh::paint
