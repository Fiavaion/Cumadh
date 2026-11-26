#pragma once

// How much memory this process and the machine have (PRD M2 "max level guard with
// memory estimate"; the measurement behind cumadh_multires_bench, docs/STATUS.md M2).
//
// Each OS counts memory its own way; the fields below name the closest match:
//   Windows  used = private bytes (commit charge), peak = peak commit charge;
//   macOS    used = physical footprint, peak = the footprint's lifetime peak;
//   Linux    used = resident set (VmRSS), peak = its high-water mark (VmHWM).
// Private bytes and the footprint count memory that is allocated and touched whether
// or not it is resident; Linux's resident set can undercount swapped-out pages.

#include <cstdint>
#include <optional>

namespace cumadh::platform {

struct ProcessMemory {
    uint64_t usedBytes = 0;
    uint64_t peakBytes = 0;
    // Physical memory the process has resident now (Windows working set, macOS resident
    // size, Linux VmRSS), and the page faults it has taken since it started (Windows
    // counts soft and hard faults together; macOS all faults; Linux minor + major).
    uint64_t residentBytes = 0;
    uint64_t pageFaults = 0;
};

struct SystemMemory {
    uint64_t totalBytes = 0;     // physical RAM
    uint64_t availableBytes = 0; // RAM free for new allocations without paging
};

// Nullopt if the OS does not report it.
std::optional<ProcessMemory> processMemory();
std::optional<SystemMemory> systemMemory();

} // namespace cumadh::platform
