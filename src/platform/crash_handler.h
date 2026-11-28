#pragma once

// Crash handler interface. Each OS has its own implementation file in this directory;
// CMake compiles exactly one of them. Nothing outside platform/ includes OS headers.
//
// When the process crashes the handler writes one fixed line naming the cause to stderr
// ("Cumadh crashed: access violation") and a crash file into the crash directory, then lets
// the OS terminate the process as usual (PRD §5 Stability, M6; ADR-028). The file is named
// by the time the handler was installed (the session's start) and the process id:
//   Windows      a minidump, cumadh-<UTC yyyyMMdd-HHmmss>-<pid>.dmp (dbghelp's
//                MiniDumpWriteDump: threads, stacks, the exception record), written on a
//                helper thread so a stack overflow still gets one. abort() (and with it
//                std::terminate), an invalid parameter in a C runtime call and a pure
//                virtual call get the same dump, with the handler's own stack in place
//                of an exception record (TD-031);
//   macOS/Linux  a short text report, cumadh-<UTC time>-<pid>.txt, naming the signal; the OS's
//                core dump or crash report stays the full record (TD-030).
// Little else runs in the handler: after a crash the heap may be corrupt and other
// threads may hold locks, so logging libraries, allocation and callbacks are unsafe
// there; the crash file's path is built when the handler is installed. Messages already
// logged at warn level or above are on disk (the logger flushes them immediately).
// The session marker that tells the next start a session crashed is the application's
// (app/recovery.h): the handler does not touch it, so a kill leaves the same trace.

#include <filesystem>

namespace cumadh::platform {

// Installs the process-wide handler. `crashDirectory`: where crash files go (created if
// missing; empty: no crash file, only the stderr line). Safe to call more than once; the
// last directory wins. Keeps the newest `keep` crash files there, removing older ones.
void installCrashHandler(const std::filesystem::path& crashDirectory = {}, int keep = 10);

// Gives the calling thread what the handler needs to report a stack overflow on it: stack
// kept back for the handler on Windows, an alternate signal stack elsewhere. Both are per
// thread, and installCrashHandler does it for the thread that calls it only, so each
// long-lived worker thread calls this once when it starts (TD-045). Safe before the handler
// is installed and more than once.
void prepareThreadForCrashes();

// How crashForTest ends the process.
enum class TestCrash {
    InvalidAccess,       // a write through a null pointer
    Abort,               // std::abort()
    InvalidParameter,    // an invalid parameter in a C runtime call (Windows; abort() elsewhere)
    WorkerStackOverflow, // endless recursion on a thread that called prepareThreadForCrashes
};

// Crashes the process on purpose, as a real fault would, so the handler runs
// (cumadh --crash-test, TD-003). No dialog waits for a click. Does not return.
[[noreturn]] void crashForTest(TestCrash kind = TestCrash::InvalidAccess);

} // namespace cumadh::platform
