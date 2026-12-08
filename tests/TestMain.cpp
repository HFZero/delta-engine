#include "AllocCounter.h"
#include <catch2/catch_session.hpp>
#include <cstdlib>
#include <juce_events/juce_events.h>
#include <new>

namespace dtest
{
thread_local bool g_trackAllocs = false;
thread_local long g_allocCount = 0;
std::atomic<bool> g_trackAllThreads { false };
thread_local bool g_countsForAnyThread = false;
std::atomic<long> g_allocAnyThread { 0 };
} // namespace dtest

// Global allocation hooks so tests can prove the audio path does not allocate.
static void* trackedAlloc(std::size_t n, std::size_t align = 0)
{
    if (dtest::g_trackAllocs)
        ++dtest::g_allocCount;
    if (dtest::g_countsForAnyThread && dtest::g_trackAllThreads.load(std::memory_order_relaxed))
        dtest::g_allocAnyThread.fetch_add(1, std::memory_order_relaxed);
    void* p = nullptr;
    if (align > 0)
    {
        if (posix_memalign(&p, align < sizeof(void*) ? sizeof(void*) : align, n == 0 ? 1 : n) != 0)
            p = nullptr;
    }
    else
        p = std::malloc(n == 0 ? 1 : n);
    if (p == nullptr)
        throw std::bad_alloc();
    return p;
}

void* operator new(std::size_t n) { return trackedAlloc(n); }
void* operator new[](std::size_t n) { return trackedAlloc(n); }
void* operator new(std::size_t n, std::align_val_t a) { return trackedAlloc(n, static_cast<std::size_t>(a)); }
void* operator new[](std::size_t n, std::align_val_t a) { return trackedAlloc(n, static_cast<std::size_t>(a)); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit; // message manager for plugin-hosting classes
    return Catch::Session().run(argc, argv);
}
