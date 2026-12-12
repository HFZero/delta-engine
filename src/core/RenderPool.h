// Worker threads for the parallel part of the audio callback (docs/MULTICORE_RENDER.md).
// The audio thread calls run(): jobs 0..n-1 are shared between the audio thread itself and the workers, and run()
// returns when every job has finished. Nothing in run() or in a worker's loop allocates, locks or does I/O.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <juce_audio_basics/juce_audio_basics.h>
#include <semaphore>
#include <thread>

namespace delta
{

class RenderPool
{
public:
    static constexpr int maxThreads = 16;     // total, the audio thread included
    static constexpr int maxJobs = 4096;      // fits the 16-bit job fields of the ticket word

    using JobFn = void (*)(void* context, int job) noexcept;

    RenderPool();
    ~RenderPool();
    RenderPool(const RenderPool&) = delete;
    RenderPool& operator=(const RenderPool&) = delete;

    /** Any non-audio thread. Total threads that render, the audio thread included (1 = serial, no worker is woken).
        Creates workers when needed; extra workers stay parked. Clamped to 1..maxThreads. */
    void setThreads(int total);
    int threads() const noexcept { return active.load(std::memory_order_relaxed); }

    /** Optional hook called on each worker thread once, when it starts (the workgroup join goes here). */
    void setWorkerStartHook(void (*hook)(void* context, int workerIndex), void* context);

    /** Any non-audio thread (audioDeviceAboutToStart). The device's audio workgroup: every worker joins it, on its
        own thread, the next time it is idle (start, before parking, after waking), and rejoins when it changes.
        A disengaged workgroup (Linux, tests) means the workers stay ordinary threads. macOS also puts each
        worker on a time-constraint (real-time) policy sized from the buffer; see setRealtimeBudget. */
    void setWorkgroup(const juce::AudioWorkgroup& wg);
    /** Any non-audio thread. Nominal buffer period and the computation share a worker may use, for the macOS
        time-constraint policy of workers started from now on and of those that rejoin. No effect elsewhere. */
    void setRealtimeBudget(double bufferPeriodSeconds) noexcept;
    /** Workers currently joined to the workgroup (any thread). */
    int workersInWorkgroup() const noexcept { return joined.load(std::memory_order_relaxed); }

    /** Audio thread only. Runs `fn(context, job)` for job = 0..numJobs-1 and waits for all of them. */
    void run(JobFn fn, void* context, int numJobs) noexcept;

    /** Cumulative counters (any thread). */
    std::uint64_t parallelRuns() const noexcept { return runs.load(std::memory_order_relaxed); }
    std::uint64_t jobsOnWorkers() const noexcept { return workerJobs.load(std::memory_order_relaxed); }
    /** Longest time the audio thread waited for workers after running out of jobs of its own, ns (since the last call). */
    std::int64_t takeWorstWaitNs() noexcept { return worstWaitNs.exchange(0, std::memory_order_relaxed); }

private:
    struct Worker
    {
        std::thread thread;
        std::atomic<bool> parked { false };
        std::counting_semaphore<> wake { 0 };
    };

    void workerMain(int index) noexcept;
    void syncWorkgroup(juce::WorkgroupToken& token, std::uint32_t& seen, bool& isJoined) noexcept;
    /** Claims and runs jobs of the current run. Returns the number it ran. */
    int drain() noexcept;

    std::array<std::unique_ptr<Worker>, maxThreads - 1> workers;
    std::atomic<int> created { 0 };
    std::atomic<int> active { 1 };
    std::atomic<bool> quit { false };

    // ticket: epoch (32) | numJobs (16) | next job (16). A claim is a CAS on the whole word, so a worker that is late
    // can never take a job of a later run with the function of an earlier one.
    std::atomic<std::uint64_t> ticket { 0 };
    std::atomic<int> remaining { 0 };
    JobFn fnNow = nullptr;
    void* ctxNow = nullptr;

    std::mutex wgMutex; // taken only on a workgroup change, never per block
    juce::AudioWorkgroup workgroup;
    std::atomic<std::uint32_t> wgGeneration { 0 };
    std::atomic<int> joined { 0 };
    std::atomic<double> rtPeriod { 0.0 };

    void (*startHook)(void*, int) = nullptr;
    void* startHookCtx = nullptr;

    std::atomic<std::uint64_t> runs { 0 }, workerJobs { 0 };
    std::atomic<std::int64_t> worstWaitNs { 0 };
};

} // namespace delta
