// macOS and Linux crash handler: fatal-signal handlers.
//
// A signal handler may only call async-signal-safe functions, so this one does nothing
// but write(2) fixed strings and re-raise the signal. It runs on its own stack
// (sigaltstack) so that a stack overflow, which arrives as SIGSEGV, can still be reported.

#include "platform/crash_handler.h"

#include <signal.h> // POSIX sigaction/sigaltstack, not only the C++ <csignal> subset
#include <unistd.h>

#include <cstring>

namespace cre::platform {
namespace {

constexpr int kFatalSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

// Static so the handler never allocates; 64 KiB is comfortably above MINSIGSTKSZ.
alignas(16) char g_alternateStack[64 * 1024];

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
void writeToStderr(const char* text) {
    const ssize_t ignored = write(STDERR_FILENO, text, std::strlen(text));
    (void)ignored;
}

void onFatalSignal(int signalNumber) {
    writeToStderr("Cré crashed: ");
    writeToStderr(describe(signalNumber));
    writeToStderr("\n");
    // SA_RESETHAND restored the default action, so re-raising terminates the process
    // the normal way (core dump, macOS crash report).
    raise(signalNumber);
}

} // namespace

void installCrashHandler() {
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

} // namespace cre::platform
