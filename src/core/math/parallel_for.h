#pragma once

// A fork-join loop over an index range for the few large, embarrassingly parallel loops
// of an edit (recomputing a layer's final positions, refitting BVH leaves, building a
// vertex patch; ADR-013). Deterministic by construction: every index is handled exactly
// once, by one call of `body`, and the callers only write data that no other index
// touches, so the result does not depend on the number of threads or their timing.

#include <algorithm>
#include <cstddef>
#include <exception>
#include <thread>
#include <vector>

namespace cumadh {

inline constexpr unsigned kMostParallelThreads = 16;

// Calls body(begin, end) on contiguous chunks covering [0, count): one chunk inline when
// count < minParallel (a small edit pays no thread start), else one chunk per thread on
// up to kMostParallelThreads threads, the calling thread taking the first. An exception
// thrown by a chunk (running out of memory) is rethrown here after every thread joined.
template <typename Body>
void parallelFor(std::size_t count, std::size_t minParallel, Body&& body) {
    const unsigned hardware = std::clamp(std::thread::hardware_concurrency(), 1u, kMostParallelThreads);
    const std::size_t threads = count < minParallel ? 1 : std::min<std::size_t>(hardware, count);
    if (threads <= 1) {
        if (count > 0) {
            body(std::size_t{0}, count);
        }
        return;
    }
    const std::size_t chunk = (count + threads - 1) / threads;
    std::vector<std::exception_ptr> errors(threads);
    std::vector<std::thread> workers;
    workers.reserve(threads - 1);
    for (std::size_t t = 1; t < threads; ++t) {
        const std::size_t begin = t * chunk;
        const std::size_t end = std::min(count, begin + chunk);
        if (begin < end) {
            workers.emplace_back([&body, &errors, t, begin, end] {
                try {
                    body(begin, end);
                } catch (...) {
                    errors[t] = std::current_exception();
                }
            });
        }
    }
    try {
        body(std::size_t{0}, std::min(count, chunk));
    } catch (...) {
        errors[0] = std::current_exception();
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
    for (const std::exception_ptr& error : errors) {
        if (error) {
            std::rethrow_exception(error);
        }
    }
}

} // namespace cumadh
