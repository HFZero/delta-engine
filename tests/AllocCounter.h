// Counts heap allocations made by the current thread while armed (see TestMain.cpp).
#pragma once
#include <atomic>
namespace dtest
{
/** Counts allocations of the threads that opted in (g_countsForAnyThread) while true. */
extern std::atomic<bool> g_trackAllThreads;
extern thread_local bool g_countsForAnyThread; // set on the render pool workers by the test
extern std::atomic<long> g_allocAnyThread;
extern thread_local bool g_trackAllocs;
extern thread_local long g_allocCount;

struct ScopedAllocTracking
{
    ScopedAllocTracking() { g_allocCount = 0; g_trackAllocs = true; }
    ~ScopedAllocTracking() { g_trackAllocs = false; }
    long count() const { return g_allocCount; }
};
} // namespace dtest
