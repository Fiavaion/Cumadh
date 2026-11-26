#include "platform/process_memory.h"

#include <mach/mach.h>
#include <sys/sysctl.h>
#include <sys/types.h>

namespace cumadh::platform {

std::optional<ProcessMemory> processMemory() {
    task_vm_info_data_t info = {};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
        KERN_SUCCESS) {
        return std::nullopt;
    }
    task_events_info_data_t events = {};
    mach_msg_type_number_t eventCount = TASK_EVENTS_INFO_COUNT;
    const uint64_t faults = task_info(mach_task_self(), TASK_EVENTS_INFO,
                                      reinterpret_cast<task_info_t>(&events), &eventCount) == KERN_SUCCESS
                                ? static_cast<uint64_t>(events.faults)
                                : 0;
    // The peak is a signed ledger value; it is never negative.
    return ProcessMemory{info.phys_footprint, static_cast<uint64_t>(info.ledger_phys_footprint_peak),
                         info.resident_size, faults};
}

std::optional<SystemMemory> systemMemory() {
    uint64_t total = 0;
    size_t size = sizeof(total);
    if (sysctlbyname("hw.memsize", &total, &size, nullptr, 0) != 0) {
        return std::nullopt;
    }
    vm_statistics64_data_t stats = {};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_size_t pageSize = 0;
    if (host_page_size(mach_host_self(), &pageSize) != KERN_SUCCESS ||
        host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats),
                          &count) != KERN_SUCCESS) {
        return std::nullopt;
    }
    // Free pages plus inactive ones (clean file cache the system hands out on demand).
    const uint64_t available = (uint64_t{stats.free_count} + stats.inactive_count) * pageSize;
    return SystemMemory{total, available};
}

} // namespace cumadh::platform
