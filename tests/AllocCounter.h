// Counts heap allocations made by the current thread while armed (see TestMain.cpp).
#pragma once
namespace dtest
{
extern thread_local bool g_trackAllocs;
extern thread_local long g_allocCount;

struct ScopedAllocTracking
{
    ScopedAllocTracking() { g_allocCount = 0; g_trackAllocs = true; }
    ~ScopedAllocTracking() { g_trackAllocs = false; }
    long count() const { return g_allocCount; }
};
} // namespace dtest
