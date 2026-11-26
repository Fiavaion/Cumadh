#pragma once

// What a thread's entry function does with an exception. An exception that leaves the
// function a std::thread or QThread runs ends the whole process (std::terminate), so
// every worker and job thread runs its work through runCatching and turns a failure into
// an error result its owner reports (M4 review B1: a hostile .cumadh ran a job thread out of
// memory and the application vanished with it). Running out of memory is told apart, so
// the message can say so.

#include <exception>
#include <new>
#include <string>

namespace cumadh {

struct ThreadFailure {
    enum class Kind { None, OutOfMemory, Exception };
    Kind kind = Kind::None;
    std::string what; // the exception's own message (Kind::Exception), English

    bool failed() const { return kind != Kind::None; }
    // English, for logs: "out of memory" or the exception's message.
    std::string describe() const {
        switch (kind) {
        case Kind::None: return {};
        case Kind::OutOfMemory: return "out of memory";
        case Kind::Exception: return what.empty() ? std::string("an unexpected error") : what;
        }
        return {};
    }
};

// Calls work() and returns what, if anything, it threw. Never throws itself.
template <typename Work>
ThreadFailure runCatching(Work&& work) noexcept {
    ThreadFailure failure;
    try {
        work();
    } catch (const std::bad_alloc&) {
        failure.kind = ThreadFailure::Kind::OutOfMemory;
    } catch (const std::exception& e) {
        failure.kind = ThreadFailure::Kind::Exception;
        try {
            failure.what = e.what();
        } catch (...) { // no memory left for the message: the kind is enough
        }
    } catch (...) {
        failure.kind = ThreadFailure::Kind::Exception;
    }
    return failure;
}

} // namespace cumadh
