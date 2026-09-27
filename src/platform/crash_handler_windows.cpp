// Windows crash handler: an unhandled-exception filter (structured exception handling).
//
// The filter runs on the crashing thread, possibly with a corrupt heap, other threads
// holding locks, or (for a stack overflow) almost no stack left. So it only writes a
// fixed line to the stderr handle with WriteFile, which needs neither heap nor locks.

#include "platform/crash_handler.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstring>

namespace cre::platform {
namespace {

const char* describe(DWORD exceptionCode) {
    switch (exceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
    default: return "unhandled structured exception";
    }
}

void writeToStderr(const char* text) {
    const HANDLE stderrHandle = GetStdHandle(STD_ERROR_HANDLE);
    if (stderrHandle == nullptr || stderrHandle == INVALID_HANDLE_VALUE) {
        return; // a GUI process launched without redirection has no stderr
    }
    DWORD written = 0;
    WriteFile(stderrHandle, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* info) {
    writeToStderr("Cré crashed: ");
    writeToStderr(describe(info->ExceptionRecord->ExceptionCode));
    writeToStderr("\n");
    return EXCEPTION_CONTINUE_SEARCH; // let Windows Error Reporting handle the rest
}

} // namespace

void installCrashHandler() {
    // Reserve stack for the filter on this (the main) thread, so a stack overflow can
    // still be reported.
    ULONG guaranteeBytes = 32 * 1024;
    SetThreadStackGuarantee(&guaranteeBytes);
    SetUnhandledExceptionFilter(&onUnhandledException);
}

} // namespace cre::platform
