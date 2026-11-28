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
#include <intrin.h>

#include <atomic>
#include <crtdbg.h>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

namespace cumadh::platform {
namespace {

// Built at install time; read by the filter.
wchar_t g_dumpPath[1024] = {};
char g_dumpPathUtf8[3072] = {};
EXCEPTION_POINTERS* g_exception = nullptr;
DWORD g_crashingThread = 0;
// The first report wins: abort() after a reported pure virtual call, or a second thread
// crashing meanwhile, must not write over the dump.
std::atomic<bool> g_reported{false};

// MSVC's code for a C++ exception ("msc" behind 0xE0).
constexpr DWORD kCppException = 0xE06D7363;
// Cumadh's own code in the dump for an end that is not a structured exception (TD-031): the
// customer bit set, as RaiseException asks of application codes.
constexpr DWORD kNotAnException = 0xE0437564;

const char* describe(DWORD exceptionCode) {
    switch (exceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
    case kCppException: return "unhandled C++ exception";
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

// Writes the dump and the stderr lines, once per process.
void report(EXCEPTION_POINTERS* info, const char* what) {
    if (g_reported.exchange(true)) {
        return;
    }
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
    writeToStderr(what);
    writeToStderr("\n");
    if (dumped) {
        writeToStderr("Crash dump: ");
        writeToStderr(g_dumpPathUtf8);
        writeToStderr("\n");
    }
}

LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* info) {
    report(info, describe(info->ExceptionRecord->ExceptionCode));
    return EXCEPTION_CONTINUE_SEARCH; // let Windows Error Reporting handle the rest
}

// The ends below are not structured exceptions, so the filter above never sees them
// (TD-031): the C runtime calls these instead. Each reports from where it stands, with the
// calling thread's registers as the dump's context, so the dump's stack leads back through
// the runtime to the code that failed.
void reportFromHere(const char* what) {
    CONTEXT context{};
    RtlCaptureContext(&context);
    EXCEPTION_RECORD record{};
    record.ExceptionCode = kNotAnException;
    record.ExceptionFlags = EXCEPTION_NONCONTINUABLE;
    EXCEPTION_POINTERS pointers{&record, &context};
    report(&pointers, what);
}

// abort(), and std::terminate through it (an exception thrown out of a noexcept function
// or a thread). abort() ends the process when this returns.
void onAbort(int) { reportFromHere("abort"); }

// After the dump both end as they would without a handler, so Windows Error Reporting still
// records them (review 2026-11-26): the runtime fast-fails on an invalid parameter, and calls
// abort() when a pure-call handler returns (the report above is made once, so abort() adds none).
void onInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) {
    reportFromHere("invalid parameter in a C runtime call");
    __fastfail(FAST_FAIL_INVALID_ARG);
}

void onPureCall() { reportFromHere("pure virtual function call"); }

// Recursion without end for crashForTest. The test on `depth` is never true, but keeps the
// compiler from seeing a function that recurses on every path.
__declspec(noinline) int overflowStack(volatile int* depth) {
    volatile char pad[512];
    pad[0] = static_cast<char>(*depth);
    if (*depth < 0) {
        return 0;
    }
    *depth = *depth + 1;
    return overflowStack(depth) + pad[0];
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
    prepareThreadForCrashes(); // this (the main) thread; workers call it themselves
    SetUnhandledExceptionFilter(&onUnhandledException);
    std::signal(SIGABRT, &onAbort); // process-wide in the Microsoft runtime
    _set_invalid_parameter_handler(&onInvalidParameter);
    _set_purecall_handler(&onPureCall);
}

void prepareThreadForCrashes() {
    // Stack kept back for the filter, so a stack overflow on this thread can still be
    // reported (the dump itself is written on a thread of its own).
    ULONG guaranteeBytes = 32 * 1024;
    SetThreadStackGuarantee(&guaranteeBytes);
}

void crashForTest(TestCrash kind) {
    // No "has stopped working" box, no "abort() has been called" or debug assertion box:
    // the test that crashes on purpose must not wait for a click (Windows Error Reporting
    // still records the crash as for any other).
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG);
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_DEBUG);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_DEBUG);
    switch (kind) {
    case TestCrash::InvalidAccess: break;
    case TestCrash::Abort: std::abort();
    case TestCrash::InvalidParameter: {
        static FILE* volatile noFile = nullptr;
        std::fclose(noFile); // the runtime validates its argument
        break;
    }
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
    *nowhere = 1; // an access violation, as a real fault would raise
    std::abort(); // not reached
}

} // namespace cumadh::platform
