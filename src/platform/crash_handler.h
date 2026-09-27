#pragma once

// Crash handler interface. Each OS has its own implementation file in this directory;
// CMake compiles exactly one of them. Nothing outside platform/ includes OS headers.
//
// M0 scope: when the process crashes, write one fixed line naming the cause to stderr
// ("Cré crashed: access violation") and let the OS terminate the process as usual.
// Nothing else runs in the handler: after a crash the heap may be corrupt and other
// threads may hold locks, so logging libraries, allocation and callbacks are unsafe
// there. Messages already logged at warn level or above are on disk (the logger flushes
// them immediately). Minidumps and crash recovery arrive in M6 (PRD §5 Stability).

namespace cre::platform {

// Installs the process-wide handler. Safe to call more than once.
void installCrashHandler();

} // namespace cre::platform
