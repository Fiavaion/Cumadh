#pragma once

// A fork-join loop on threads that stay alive between calls: parallelFor (parallel_for.h)
// for loops run many times a second, where starting threads every time would cost more
// than the loop (the stamp and stencil factors of every dab of a stroke, sculpt/
// dab_alpha.h). The stroke worker owns one for its lifetime (ADR-011).
//
// Deterministic by construction, like parallelFor: every index is handled exactly once,
// by one call of `body`, and callers write only data no other index touches, so the
// result does not depend on the number of threads, the chunking or the timing.
//
// The threads start on the first call that is large enough to share out, so an object
// that never needs them costs nothing. Between calls they sleep on a condition variable.
// Only one thread may call parallelFor at a time (the pool's owner).

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

namespace cumadh {

class WorkerPool {
  public:
    // `threads`: how many take part in a call, the calling thread included; 0 for the
    // hardware's count held to kMostParallelThreads (parallel_for.h).
    explicit WorkerPool(unsigned threads = 0);
    ~WorkerPool();
    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;

    unsigned threads() const { return m_threadCount; }

    // Calls body(begin, end) on contiguous chunks covering [0, count): one chunk inline
    // when count < minParallel or the pool has one thread, else chunks shared by the
    // calling thread and the pool's threads. Returns once every chunk is done. An
    // exception thrown by a chunk is rethrown here (the first one, if several threw).
    template <typename Body>
    void parallelFor(std::size_t count, std::size_t minParallel, Body&& body) {
        if (count == 0) {
            return;
        }
        if (count < minParallel || m_threadCount <= 1) {
            body(std::size_t{0}, count);
            return;
        }
        using Callable = std::remove_reference_t<Body>;
        // The address without its constness; the chunk function casts it back to Callable*.
        void* address = const_cast<void*>(static_cast<const void*>(std::addressof(body)));
        run(count, address, [](void* callable, std::size_t begin, std::size_t end) {
            (*static_cast<Callable*>(callable))(begin, end);
        });
    }

  private:
    using ChunkFunction = void (*)(void* body, std::size_t begin, std::size_t end);
    struct Job {
        void* body = nullptr;
        ChunkFunction function = nullptr;
        std::size_t count = 0;
        std::size_t chunkSize = 0;
        std::size_t chunks = 0;
    };

    void run(std::size_t count, void* body, ChunkFunction function);
    void threadLoop();
    // Takes chunks of `job` until none is left.
    void takeChunks(const Job& job);

    unsigned m_threadCount = 1;
    std::vector<std::thread> m_threads; // started by the first shared call

    std::mutex m_mutex;
    std::condition_variable m_wake;     // a new job, or stop
    std::condition_variable m_finished; // a job's last chunk done, or a thread left a job
    Job m_job;                          // guarded by m_mutex
    uint64_t m_generation = 0;          // counts jobs; guarded by m_mutex
    std::size_t m_nextChunk = 0;        // guarded by m_mutex
    std::size_t m_doneChunks = 0;       // guarded by m_mutex
    unsigned m_inJob = 0;               // threads between taking a job and leaving it
    bool m_stop = false;
    std::exception_ptr m_error;
};

} // namespace cumadh
