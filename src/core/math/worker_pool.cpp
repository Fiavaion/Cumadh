#include "core/math/worker_pool.h"

#include "core/math/parallel_for.h"

#include <algorithm>

namespace cumadh {
namespace {

// Chunks per participating thread: several, so a thread the system preempts (the
// machine is shared with the render thread and the UI) does not hold up the call.
constexpr std::size_t kChunksPerThread = 4;

} // namespace

WorkerPool::WorkerPool(unsigned threads)
    : m_threadCount(threads != 0
                        ? threads
                        : std::clamp(std::thread::hardware_concurrency(), 1u, kMostParallelThreads)) {}

WorkerPool::~WorkerPool() {
    {
        const std::lock_guard lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    for (std::thread& thread : m_threads) {
        thread.join();
    }
}

void WorkerPool::run(std::size_t count, void* body, ChunkFunction function) {
    std::unique_lock lock(m_mutex);
    if (m_threads.empty()) {
        m_threads.reserve(m_threadCount - 1);
        for (unsigned t = 1; t < m_threadCount; ++t) {
            m_threads.emplace_back([this] { threadLoop(); });
        }
    }
    // A thread that woke for the previous job after it was done may still hold it.
    m_finished.wait(lock, [this] { return m_inJob == 0; });
    const std::size_t wanted = std::min<std::size_t>(count, std::size_t{m_threadCount} * kChunksPerThread);
    m_job.body = body;
    m_job.function = function;
    m_job.count = count;
    m_job.chunkSize = (count + wanted - 1) / wanted;
    m_job.chunks = (count + m_job.chunkSize - 1) / m_job.chunkSize;
    m_nextChunk = 0;
    m_doneChunks = 0;
    m_error = nullptr;
    ++m_generation;
    const Job job = m_job;
    lock.unlock();
    m_wake.notify_all();

    takeChunks(job);

    lock.lock();
    m_finished.wait(lock, [this] { return m_doneChunks == m_job.chunks && m_inJob == 0; });
    m_job = Job{}; // nothing may run the caller's body after this returns
    if (m_error) {
        std::exception_ptr error = m_error;
        m_error = nullptr;
        lock.unlock();
        std::rethrow_exception(error);
    }
}

void WorkerPool::threadLoop() {
    uint64_t seen = 0;
    std::unique_lock lock(m_mutex);
    for (;;) {
        m_wake.wait(lock, [&] { return m_stop || m_generation != seen; });
        if (m_stop) {
            return;
        }
        seen = m_generation;
        const Job job = m_job;
        if (job.body == nullptr) {
            continue; // woke after the job was over
        }
        ++m_inJob;
        lock.unlock();
        takeChunks(job);
        lock.lock();
        --m_inJob;
        if (m_inJob == 0) {
            m_finished.notify_all();
        }
    }
}

void WorkerPool::takeChunks(const Job& job) {
    for (;;) {
        std::size_t chunk = 0;
        {
            const std::lock_guard lock(m_mutex);
            if (m_nextChunk >= job.chunks) {
                return;
            }
            chunk = m_nextChunk++;
        }
        const std::size_t begin = chunk * job.chunkSize;
        const std::size_t end = std::min(job.count, begin + job.chunkSize);
        std::exception_ptr error;
        try {
            job.function(job.body, begin, end);
        } catch (...) {
            error = std::current_exception();
        }
        const std::lock_guard lock(m_mutex);
        if (error && !m_error) {
            m_error = error;
        }
        if (++m_doneChunks == job.chunks) {
            m_finished.notify_all();
        }
    }
}

} // namespace cumadh
