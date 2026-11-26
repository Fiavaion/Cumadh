#include "platform/process_memory.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <psapi.h>

namespace cumadh::platform {

std::optional<ProcessMemory> processMemory() {
    PROCESS_MEMORY_COUNTERS_EX counters = {};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                              sizeof(counters))) {
        return std::nullopt;
    }
    return ProcessMemory{counters.PrivateUsage, counters.PeakPagefileUsage, counters.WorkingSetSize,
                         counters.PageFaultCount};
}

std::optional<SystemMemory> systemMemory() {
    MEMORYSTATUSEX status = {};
    status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) {
        return std::nullopt;
    }
    return SystemMemory{status.ullTotalPhys, status.ullAvailPhys};
}

} // namespace cumadh::platform
