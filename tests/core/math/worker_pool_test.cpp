// The persistent fork-join pool (core/math/worker_pool.h): every index exactly once, on
// every call, whatever the thread count; small loops inline; exceptions come back.

#include "core/math/worker_pool.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace cumadh;

TEST_CASE("A worker pool hands every index to exactly one call, call after call", "[math][parallel]") {
    for (const unsigned threads : {1u, 2u, 7u, 16u}) {
        WorkerPool pool(threads);
        CHECK(pool.threads() == threads);
        for (const std::size_t count :
             {std::size_t{1}, std::size_t{5}, std::size_t{1000}, std::size_t{99'991}}) {
            for (int repeat = 0; repeat < 20; ++repeat) {
                std::vector<int> visits(count, 0);
                // No Catch2 assertion inside: chunks run on the pool's threads.
                pool.parallelFor(count, 2, [&](std::size_t begin, std::size_t end) {
                    for (std::size_t i = begin; i < end; ++i) {
                        ++visits[i];
                    }
                });
                std::size_t wrong = 0;
                for (const int v : visits) {
                    wrong += v == 1 ? 0 : 1;
                }
                INFO(threads << " threads, " << count << " indices, call " << repeat);
                CHECK(wrong == 0);
            }
        }
    }
}

TEST_CASE("A worker pool runs a loop below its threshold on the calling thread", "[math][parallel]") {
    WorkerPool pool(8);
    const std::thread::id caller = std::this_thread::get_id();
    std::atomic<int> elsewhere{0};
    int calls = 0;
    pool.parallelFor(100, 101, [&](std::size_t begin, std::size_t end) {
        ++calls;
        CHECK(begin == 0);
        CHECK(end == 100);
        elsewhere += std::this_thread::get_id() == caller ? 0 : 1;
    });
    CHECK(calls == 1);
    CHECK(elsewhere == 0);
    pool.parallelFor(0, 0, [&](std::size_t, std::size_t) { ++calls; });
    CHECK(calls == 1); // nothing to do: no call
}

TEST_CASE("A worker pool rethrows a chunk's exception and stays usable", "[math][parallel]") {
    WorkerPool pool(4);
    CHECK_THROWS_AS(pool.parallelFor(1000, 1,
                                     [](std::size_t begin, std::size_t end) {
                                         if (begin <= 500 && 500 < end) {
                                             throw std::runtime_error("chunk failed");
                                         }
                                     }),
                    std::runtime_error);
    std::atomic<std::size_t> sum{0};
    pool.parallelFor(1000, 1, [&](std::size_t begin, std::size_t end) { sum += end - begin; });
    CHECK(sum == 1000);
}
