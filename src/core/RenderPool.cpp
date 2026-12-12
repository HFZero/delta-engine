#include "RenderPool.h"
#include <algorithm>
#include <chrono>
#include <juce_audio_basics/juce_audio_basics.h>

#if JUCE_MAC
 #include <mach/mach.h>
 #include <mach/mach_time.h>
 #include <mach/thread_policy.h>
#endif

#if defined(__x86_64__) || defined(_M_X64)
 #include <immintrin.h>
 #define DELTA_CPU_PAUSE() _mm_pause()
#elif defined(__aarch64__)
 #define DELTA_CPU_PAUSE() asm volatile("yield" ::: "memory")
#else
 #define DELTA_CPU_PAUSE() ((void) 0)
#endif

namespace delta
{
namespace
{
constexpr std::uint64_t pack(std::uint32_t epoch, std::uint32_t n, std::uint32_t next)
{
    return (static_cast<std::uint64_t>(epoch) << 32) | (static_cast<std::uint64_t>(n & 0xffff) << 16) | (next & 0xffff);
}
constexpr std::uint32_t jobsOf(std::uint64_t t) { return static_cast<std::uint32_t>((t >> 16) & 0xffff); }
constexpr std::uint32_t nextOf(std::uint64_t t) { return static_cast<std::uint32_t>(t & 0xffff); }
constexpr std::uint32_t epochOf(std::uint64_t t) { return static_cast<std::uint32_t>(t >> 32); }

constexpr std::int64_t spinBeforeParkNs = 300'000; // a worker stays hot this long after its last job

#if JUCE_MAC
// Real-time (time-constraint) policy for the calling thread: it must get a core within a fraction of the buffer.
void makeThreadRealtime(double periodSeconds) noexcept
{
    if (periodSeconds <= 0.0)
        return;
    mach_timebase_info_data_t tb {};
    mach_timebase_info(&tb);
    const double toAbs = (static_cast<double>(tb.denom) / static_cast<double>(tb.numer)) * 1.0e9;
    thread_time_constraint_policy_data_t pol {};
    pol.period = static_cast<std::uint32_t>(periodSeconds * toAbs);
    pol.computation = static_cast<std::uint32_t>(periodSeconds * 0.5 * toAbs);
    pol.constraint = static_cast<std::uint32_t>(periodSeconds * 0.9 * toAbs);
    pol.preemptible = 1;
    thread_policy_set(pthread_mach_thread_np(pthread_self()), THREAD_TIME_CONSTRAINT_POLICY,
                      reinterpret_cast<thread_policy_t>(&pol), THREAD_TIME_CONSTRAINT_POLICY_COUNT);
}
#endif
} // namespace

RenderPool::RenderPool() = default;

RenderPool::~RenderPool()
{
    quit.store(true);
    const int n = created.load();
    for (int i = 0; i < n; ++i)
        workers[static_cast<size_t>(i)]->wake.release();
    for (int i = 0; i < n; ++i)
        if (workers[static_cast<size_t>(i)]->thread.joinable())
            workers[static_cast<size_t>(i)]->thread.join();
}

void RenderPool::setWorkerStartHook(void (*hook)(void*, int), void* context)
{
    startHook = hook;
    startHookCtx = context;
}

void RenderPool::setThreads(int total)
{
    total = std::clamp(total, 1, maxThreads);
    // Workers are only ever added (the array is fixed, the audio thread never sees a half-built one).
    while (created.load() < total - 1)
    {
        const int i = created.load();
        workers[static_cast<size_t>(i)] = std::make_unique<Worker>();
        auto* w = workers[static_cast<size_t>(i)].get();
        w->thread = std::thread([this, i] { workerMain(i); });
        created.store(i + 1);
    }
    active.store(total);
}

int RenderPool::drain() noexcept
{
    int ran = 0;
    for (;;)
    {
        auto t = ticket.load(std::memory_order_acquire);
        if (nextOf(t) >= jobsOf(t))
            return ran;
        if (!ticket.compare_exchange_weak(t, t + 1, std::memory_order_acq_rel, std::memory_order_acquire))
            continue;
        fnNow(ctxNow, static_cast<int>(nextOf(t)));
        remaining.fetch_sub(1, std::memory_order_acq_rel);
        ++ran;
    }
}

void RenderPool::setWorkgroup(const juce::AudioWorkgroup& wg)
{
    {
        std::lock_guard<std::mutex> lk(wgMutex);
        workgroup = wg;
    }
    wgGeneration.fetch_add(1, std::memory_order_release);
}

void RenderPool::setRealtimeBudget(double bufferPeriodSeconds) noexcept
{
    rtPeriod.store(bufferPeriodSeconds, std::memory_order_relaxed);
}

// Runs on the worker itself, only when it is idle. Joining allocates, which is fine here: it happens on a change.
void RenderPool::syncWorkgroup(juce::WorkgroupToken& token, std::uint32_t& seen, bool& isJoined) noexcept
{
    const auto gen = wgGeneration.load(std::memory_order_acquire);
    if (gen == seen)
        return;
    seen = gen;
    juce::AudioWorkgroup wg;
    {
        std::lock_guard<std::mutex> lk(wgMutex);
        wg = workgroup;
    }
#if JUCE_MAC
    makeThreadRealtime(rtPeriod.load(std::memory_order_relaxed));
#endif
    wg.join(token);
    const bool now = static_cast<bool>(token);
    if (now != isJoined)
        joined.fetch_add(now ? 1 : -1, std::memory_order_relaxed);
    isJoined = now;
}

void RenderPool::workerMain(int index) noexcept
{
    juce::ScopedNoDenormals noDenormals;
    juce::WorkgroupToken token;
    std::uint32_t seenGen = 0;
    bool isJoined = false;
    syncWorkgroup(token, seenGen, isJoined);
    if (startHook != nullptr)
        startHook(startHookCtx, index);
    auto& self = *workers[static_cast<size_t>(index)];
    auto lastBusy = std::chrono::steady_clock::now();
    while (!quit.load(std::memory_order_relaxed))
    {
        if (index + 1 < active.load(std::memory_order_relaxed))
        {
            const int ran = drain();
            if (ran > 0)
            {
                workerJobs.fetch_add(static_cast<std::uint64_t>(ran), std::memory_order_relaxed);
                lastBusy = std::chrono::steady_clock::now();
                continue;
            }
            const auto t = ticket.load(std::memory_order_acquire);
            if (nextOf(t) < jobsOf(t))
                continue; // work appeared meanwhile
            const auto idleNs = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                    std::chrono::steady_clock::now() - lastBusy).count();
            if (idleNs < spinBeforeParkNs)
            {
                for (int i = 0; i < 32; ++i)
                    DELTA_CPU_PAUSE();
                continue;
            }
        }
        syncWorkgroup(token, seenGen, isJoined);
        // Park. The audio thread publishes the ticket, then looks at `parked`; we set `parked`, then look at the
        // ticket (both seq_cst), so one of the two sees the other. Whoever flips `parked` back owns the wake-up.
        self.parked.store(true, std::memory_order_seq_cst);
        const auto t = ticket.load(std::memory_order_seq_cst);
        if (quit.load(std::memory_order_seq_cst) || nextOf(t) < jobsOf(t))
        {
            if (!self.parked.exchange(false))
                self.wake.acquire(); // the audio thread already released the semaphore: consume it
        }
        else
            self.wake.acquire();
        lastBusy = std::chrono::steady_clock::now();
        syncWorkgroup(token, seenGen, isJoined);
    }
    if (isJoined)
        joined.fetch_sub(1, std::memory_order_relaxed);
}

void RenderPool::run(JobFn fn, void* context, int numJobs) noexcept
{
    const int nThreads = active.load(std::memory_order_relaxed);
    if (nThreads <= 1 || numJobs <= 1 || numJobs > maxJobs)
    {
        for (int i = 0; i < numJobs; ++i)
            fn(context, i);
        return;
    }

    fnNow = fn;
    ctxNow = context;
    remaining.store(numJobs, std::memory_order_relaxed);
    const auto epoch = epochOf(ticket.load(std::memory_order_relaxed)) + 1;
    ticket.store(pack(epoch, static_cast<std::uint32_t>(numJobs), 0), std::memory_order_seq_cst);

    const int wanted = std::min({ nThreads - 1, numJobs - 1, created.load(std::memory_order_relaxed) });
    for (int i = 0; i < wanted; ++i)
    {
        auto& w = *workers[static_cast<size_t>(i)];
        if (w.parked.load(std::memory_order_seq_cst) && w.parked.exchange(false))
            w.wake.release();
    }

    drain();

    // Out of jobs: wait for the ones a worker is still running.
    if (remaining.load(std::memory_order_acquire) > 0)
    {
        const auto w0 = std::chrono::steady_clock::now();
        int spins = 0;
        while (remaining.load(std::memory_order_acquire) > 0)
        {
            DELTA_CPU_PAUSE();
            if (++spins > 200000)
            {
                std::this_thread::yield(); // a worker was descheduled: do not burn the whole core
                spins = 0;
            }
        }
        const auto waited = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - w0).count();
        auto cur = worstWaitNs.load(std::memory_order_relaxed);
        while (waited > cur && !worstWaitNs.compare_exchange_weak(cur, waited, std::memory_order_relaxed)) {}
    }
    runs.fetch_add(1, std::memory_order_relaxed);
}

} // namespace delta
