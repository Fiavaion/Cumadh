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
//                helper thread so a stack overflow still gets one;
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

// Crashes the process on purpose with an invalid memory access, as a real fault would, so
// the handler runs (cumadh --crash-test, TD-003). Does not return.
[[noreturn]] void crashForTest();

} // namespace cumadh::platform
