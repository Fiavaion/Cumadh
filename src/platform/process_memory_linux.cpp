#include "platform/process_memory.h"

#include <sys/resource.h>
#include <unistd.h>

#include <fstream>
#include <sstream>
#include <string>

namespace cumadh::platform {
namespace {

// The value of a "Name:   1234 kB" line in a /proc file, in bytes.
std::optional<uint64_t> kilobytesField(const char* file, const std::string& name) {
    std::ifstream in(file);
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind(name + ":", 0) == 0) {
            std::istringstream fields(line.substr(name.size() + 1));
            uint64_t kilobytes = 0;
            if (fields >> kilobytes) {
                return kilobytes * 1024;
            }
        }
    }
    return std::nullopt;
}

} // namespace

std::optional<ProcessMemory> processMemory() {
    const std::optional<uint64_t> used = kilobytesField("/proc/self/status", "VmRSS");
    const std::optional<uint64_t> peak = kilobytesField("/proc/self/status", "VmHWM");
    if (!used || !peak) {
        return std::nullopt;
    }
    rusage usage = {};
    const uint64_t faults =
        getrusage(RUSAGE_SELF, &usage) == 0 ? static_cast<uint64_t>(usage.ru_minflt + usage.ru_majflt) : 0;
    return ProcessMemory{*used, *peak, *used, faults};
}

std::optional<SystemMemory> systemMemory() {
    const long pages = sysconf(_SC_PHYS_PAGES);
    const long pageSize = sysconf(_SC_PAGE_SIZE);
    const std::optional<uint64_t> available = kilobytesField("/proc/meminfo", "MemAvailable");
    if (pages <= 0 || pageSize <= 0 || !available) {
        return std::nullopt;
    }
    return SystemMemory{static_cast<uint64_t>(pages) * static_cast<uint64_t>(pageSize), *available};
}

} // namespace cumadh::platform
