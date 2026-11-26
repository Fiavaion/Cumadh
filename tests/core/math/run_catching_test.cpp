// What a thread's entry function does with an exception (core/math/run_catching.h, M4
// review B1): out of memory, any other exception and a non-standard throw all come back
// as a failure, never through the caller.

#include "core/math/run_catching.h"

#include <catch2/catch_test_macros.hpp>

#include <new>
#include <stdexcept>
#include <thread>

using namespace cumadh;

TEST_CASE("runCatching turns what a thread's work throws into a failure", "[math][thread]") {
    const ThreadFailure none = runCatching([] {});
    CHECK_FALSE(none.failed());
    CHECK(none.describe().empty());

    const ThreadFailure memory = runCatching([] { throw std::bad_alloc(); });
    CHECK(memory.kind == ThreadFailure::Kind::OutOfMemory);
    CHECK(memory.describe() == "out of memory");

    const ThreadFailure other = runCatching([] { throw std::runtime_error("the disk is full"); });
    CHECK(other.kind == ThreadFailure::Kind::Exception);
    CHECK(other.describe() == "the disk is full");

    const ThreadFailure odd = runCatching([] { throw 42; });
    CHECK(odd.kind == ThreadFailure::Kind::Exception);
    CHECK_FALSE(odd.describe().empty());
}

TEST_CASE("A thread whose work runs out of memory reports it and the process goes on", "[math][thread]") {
    ThreadFailure seen;
    std::thread thread([&seen] {
        seen = runCatching([] {
            // A request no allocator can meet, as a hostile file's sizes asked for.
            throw std::bad_alloc();
        });
    });
    thread.join();
    CHECK(seen.kind == ThreadFailure::Kind::OutOfMemory);
}
