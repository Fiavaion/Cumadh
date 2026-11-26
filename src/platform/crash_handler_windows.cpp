// Windows crash handler: an unhandled-exception filter (structured exception handling) that
// writes a minidump and one stderr line (crash_handler.h, ADR-028).
//
// The filter runs on the crashing thread, possibly with a corrupt heap, other threads
// holding locks, or (for a stack overflow) almost no stack left. So the dump's path is
// built when the handler is installed, the dump is written by a fresh thread (its own
// stack; CreateThread does not use the C runtime's heap) that the filter waits for, and the
// stderr line goes out with WriteFile, which needs neither heap nor locks. dbghelp.dll, which
// provides MiniDumpWriteDump, is part of Windows.

#include "platform/crash_handler.h"

#include "platform/crash_files.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// dbghelp.h needs windows.h first.
#include <dbghelp.h>

#include <cstdlib>
#include <cstring>
#include <string>

namespace cumadh::platform {
namespace {

// Built at install time; read by the filter.
wchar_t g_dumpPath[1024] = {};
char g_dumpPathUtf8[3072] = {};
EXCEPTION_POINTERS* g_exception = nullptr;
DWORD g_crashingThread = 0;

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

DWORD WINAPI writeDump(LPVOID) {
    const HANDLE file =
        CreateFileW(g_dumpPath, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return 1;
    }
    MINIDUMP_EXCEPTION_INFORMATION exception{};
    exception.ThreadId = g_crashingThread;
    exception.ExceptionPointers = g_exception;
    exception.ClientPointers = FALSE;
    const auto type = static_cast<MINIDUMP_TYPE>(MiniDumpNormal | MiniDumpWithThreadInfo);
    const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type,
                                      g_exception != nullptr ? &exception : nullptr, nullptr, nullptr);
    CloseHandle(file);
    return ok ? 0 : 2;
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* info) {
    bool dumped = false;
    if (g_dumpPath[0] != L'\0') {
        g_exception = info;
        g_crashingThread = GetCurrentThreadId();
        // A small stack is plenty for dbghelp; the crashing thread may have none left.
        const HANDLE writer = CreateThread(nullptr, 256 * 1024, &writeDump, nullptr, 0, nullptr);
        if (writer != nullptr) {
            DWORD code = 1;
            if (WaitForSingleObject(writer, 30'000) == WAIT_OBJECT_0 && GetExitCodeThread(writer, &code)) {
                dumped = code == 0;
            }
            CloseHandle(writer);
        }
    }
    writeToStderr("Cumadh crashed: ");
    writeToStderr(describe(info->ExceptionRecord->ExceptionCode));
    writeToStderr("\n");
    if (dumped) {
        writeToStderr("Crash dump: ");
        writeToStderr(g_dumpPathUtf8);
        writeToStderr("\n");
    }
    return EXCEPTION_CONTINUE_SEARCH; // let Windows Error Reporting handle the rest
}

} // namespace

void installCrashHandler(const std::filesystem::path& crashDirectory, int keep) {
    g_dumpPath[0] = L'\0';
    g_dumpPathUtf8[0] = '\0';
    if (!crashDirectory.empty()) {
        detail::prepareCrashDirectory(crashDirectory, keep);
        const std::filesystem::path path = detail::crashFilePath(crashDirectory, ".dmp").make_preferred();
        const std::wstring wide = path.wstring();
        const std::u8string utf8 = path.u8string();
        if (wide.size() < std::size(g_dumpPath) && utf8.size() < std::size(g_dumpPathUtf8)) {
            std::memcpy(g_dumpPath, wide.c_str(), (wide.size() + 1) * sizeof(wchar_t));
            std::memcpy(g_dumpPathUtf8, utf8.c_str(), utf8.size() + 1);
        }
    }
    // Reserve stack for the filter on this (the main) thread, so a stack overflow can
    // still be reported.
    ULONG guaranteeBytes = 32 * 1024;
    SetThreadStackGuarantee(&guaranteeBytes);
    SetUnhandledExceptionFilter(&onUnhandledException);
}

void crashForTest() {
    // No "has stopped working" box: the test that crashes on purpose must not wait for a
    // click (Windows Error Reporting still records the crash as for any other).
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    static volatile int* volatile nowhere = nullptr;
    *nowhere = 1; // an access violation, as a real fault would raise
    std::abort(); // not reached
}

} // namespace cumadh::platform
