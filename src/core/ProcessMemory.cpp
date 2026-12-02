#include "ProcessMemory.h"

#if defined(__APPLE__)
 #include <mach/mach.h>
#elif defined(__linux__)
 #include <cstdio>
 #include <unistd.h>
#endif

namespace delta
{

std::int64_t processRssBytes()
{
#if defined(__APPLE__)
    mach_task_basic_info info {};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS)
        return 0;
    return static_cast<std::int64_t>(info.resident_size);
#elif defined(__linux__)
    // Reading our own /proc/self/statm is not process spawning.
    std::FILE* f = std::fopen("/proc/self/statm", "r");
    if (f == nullptr)
        return 0;
    long total = 0, resident = 0;
    const int n = std::fscanf(f, "%ld %ld", &total, &resident);
    std::fclose(f);
    if (n != 2)
        return 0;
    return static_cast<std::int64_t>(resident) * static_cast<std::int64_t>(::sysconf(_SC_PAGESIZE));
#else
    return 0;
#endif
}

} // namespace delta
