// macOS and Linux crash handler: fatal-signal handlers (crash_handler.h, ADR-028).
//
// A signal handler may only call async-signal-safe functions, so this one does nothing
// but write(2) fixed strings to stderr and to a crash report opened with open(2), whose
// path was built when the handler was installed, and re-raise the signal. It runs on its
// own stack (sigaltstack) so that a stack overflow, which arrives as SIGSEGV, can still be
// reported. No minidump: the OS's core dump or macOS crash report is the full record
// (TD-030).

#include "platform/crash_handler.h"

#include "platform/crash_files.h"

#include <fcntl.h>
#include <signal.h> // POSIX sigaction/sigaltstack, not only the C++ <csignal> subset
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

namespace cumadh::platform {
namespace {

constexpr int kFatalSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

// Static so the handler never allocates; 64 KiB is comfortably above MINSIGSTKSZ.
alignas(16) char g_alternateStack[64 * 1024];
// The crash report's path, built at install time; empty: none.
char g_reportPath[4096] = {};

const char* describe(int signalNumber) {
    switch (signalNumber) {
    case SIGSEGV: return "SIGSEGV (invalid memory access)";
    case SIGBUS: return "SIGBUS (bus error)";
    case SIGILL: return "SIGILL (illegal instruction)";
    case SIGFPE: return "SIGFPE (arithmetic error)";
    case SIGABRT: return "SIGABRT (abort)";
    default: return "fatal signal";
    }
}

// write(2) is async-signal-safe; strlen on a string literal is too in practice
// (it touches no global state).
void writeTo(int fd, const char* text) {
    const ssize_t ignored = write(fd, text, std::strlen(text));
    (void)ignored;
}

void onFatalSignal(int signalNumber) {
    writeTo(STDERR_FILENO, "Cumadh crashed: ");
    writeTo(STDERR_FILENO, describe(signalNumber));
    writeTo(STDERR_FILENO, "\n");
    if (g_reportPath[0] != '\0') {
        const int fd = open(g_reportPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) {
            writeTo(fd, "Cumadh crashed: ");
            writeTo(fd, describe(signalNumber));
            writeTo(fd, "\n");
            close(fd);
            writeTo(STDERR_FILENO, "Crash report: ");
            writeTo(STDERR_FILENO, g_reportPath);
            writeTo(STDERR_FILENO, "\n");
        }
    }
    // SA_RESETHAND restored the default action, so re-raising terminates the process
    // the normal way (core dump, macOS crash report).
    raise(signalNumber);
}

} // namespace

void installCrashHandler(const std::filesystem::path& crashDirectory, int keep) {
    g_reportPath[0] = '\0';
    if (!crashDirectory.empty()) {
        detail::prepareCrashDirectory(crashDirectory, keep);
        const std::string path = detail::crashFilePath(crashDirectory, ".txt").string();
        if (path.size() < sizeof(g_reportPath)) {
            std::memcpy(g_reportPath, path.c_str(), path.size() + 1);
        }
    }

    stack_t alternateStack{};
    alternateStack.ss_sp = g_alternateStack;
    alternateStack.ss_size = sizeof(g_alternateStack);
    sigaltstack(&alternateStack, nullptr);

    struct sigaction action{};
    action.sa_handler = &onFatalSignal;
    action.sa_flags = SA_RESETHAND | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (int signalNumber : kFatalSignals) {
        sigaction(signalNumber, &action, nullptr);
    }
}

namespace {

// A thread's alternate signal stack, taken away again when the thread ends.
struct AlternateStack {
    std::unique_ptr<char[]> memory;
    ~AlternateStack() {
        if (memory) {
            stack_t off{};
            off.ss_flags = SS_DISABLE;
            sigaltstack(&off, nullptr);
        }
    }
};

// Recursion without end for crashForTest. The test on `depth` is never true, but keeps the
// compiler from seeing a function that recurses on every path.
[[gnu::noinline]] int overflowStack(volatile int* depth) {
    volatile char pad[512];
    pad[0] = static_cast<char>(*depth);
    if (*depth < 0) {
        return 0;
    }
    *depth = *depth + 1;
    return overflowStack(depth) + pad[0];
}

} // namespace

void prepareThreadForCrashes() {
    // The handler runs on the alternate stack (SA_ONSTACK), which is per thread: without
    // one a stack overflow leaves the handler no stack to run on.
    static thread_local AlternateStack stack;
    if (stack.memory) {
        return;
    }
    stack.memory = std::make_unique<char[]>(sizeof(g_alternateStack));
    stack_t alternateStack{};
    alternateStack.ss_sp = stack.memory.get();
    alternateStack.ss_size = sizeof(g_alternateStack);
    sigaltstack(&alternateStack, nullptr);
}

void crashForTest(TestCrash kind) {
    switch (kind) {
    case TestCrash::InvalidAccess: break;
    case TestCrash::Abort:
    case TestCrash::InvalidParameter: std::abort(); // no runtime parameter checks here
    case TestCrash::WorkerStackOverflow: {
        std::thread worker([] {
            prepareThreadForCrashes();
            volatile int depth = 0;
            overflowStack(&depth);
        });
        worker.join();
        break;
    }
    }
    static volatile int* volatile nowhere = nullptr;
    *nowhere = 1; // SIGSEGV, as a real fault would raise
    std::abort(); // not reached
}

} // namespace cumadh::platform
