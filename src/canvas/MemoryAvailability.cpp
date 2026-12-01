#include "MemoryAvailability.h"
#include <climits>
#include <cstdint>
#include <cstdio>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <unistd.h>
#endif

namespace komapaint {
bool systemMemoryAvailable(std::size_t bytes) noexcept
{
    if (!bytes) return true;
#if defined(_WIN32)
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        if (bytes > status.ullAvailPhys || bytes > status.ullAvailPageFile) return false;
    }
    // Use Windows' own low-memory notification rather than inventing a fixed
    // history quota or a per-machine free-memory threshold.
    struct Notification {
        HANDLE handle = CreateMemoryResourceNotification(LowMemoryResourceNotification);
        ~Notification() { if (handle) CloseHandle(handle); }
    };
    static Notification notification;
    BOOL low = FALSE;
    if (notification.handle && QueryMemoryResourceNotification(notification.handle, &low) && low) return false;
#elif defined(__APPLE__)
    // macOS has no Windows-style low-memory notification. Free + inactive +
    // speculative pages are the memory the kernel can hand out without
    // paging active working sets; allocation failure remains the final guard.
    mach_port_t host = mach_host_self();
    vm_size_t pageSize = 0;
    vm_statistics64_data_t stats{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    const bool measured =
        host_page_size(host, &pageSize) == KERN_SUCCESS && pageSize > 0
        && host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count) == KERN_SUCCESS;
    mach_port_deallocate(mach_task_self(), host);
    if (measured) {
        const unsigned long long freePages = static_cast<unsigned long long>(stats.free_count)
            + stats.inactive_count + stats.speculative_count;
        if (freePages > ULLONG_MAX / pageSize) return true;
        if (bytes > freePages * pageSize) return false;
    }
#elif defined(__linux__)
    // MemAvailable includes reclaimable cache; MemFree alone rejects healthy
    // Linux systems. If procfs is unavailable, rely on allocation failure.
    if (FILE* f = std::fopen("/proc/meminfo", "r")) {
        char line[256]; unsigned long long kb = 0;
        while (std::fgets(line, sizeof(line), f)) {
            if (std::sscanf(line, "MemAvailable: %llu kB", &kb) == 1) {
                if (bytes / 1024ULL + (bytes % 1024 != 0) > kb) {
                    std::fclose(f);
                    return false;
                }
                break;
            }
        }
        std::fclose(f);
    }
    // Common cgroup-v2 container layout. Nested/nonstandard mounts may not
    // be observable here, so allocation failure handling remains essential.
    unsigned long long maximum = 0, current = 0;
    bool hasMaximum = false, hasCurrent = false;
    if (FILE* f = std::fopen("/sys/fs/cgroup/memory.max", "r")) {
        hasMaximum = std::fscanf(f, "%llu", &maximum) == 1; std::fclose(f);
    }
    if (FILE* f = std::fopen("/sys/fs/cgroup/memory.current", "r")) {
        hasCurrent = std::fscanf(f, "%llu", &current) == 1; std::fclose(f);
    }
    if (hasMaximum && hasCurrent && (current >= maximum || bytes > maximum - current)) return false;
#endif
    return true;
}
}
