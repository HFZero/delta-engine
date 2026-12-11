// Worker threads for the parallel part of the audio callback (docs/MULTICORE_RENDER.md).
// The audio thread calls run(): jobs 0..n-1 are shared between the audio thread itself and the workers, and run()
// returns when every job has finished. Nothing in run() or in a worker's loop allocates, locks or does I/O.
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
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
    /** Any thread. Asks every worker to run the start hook again (before its next job): the device, and so its
        workgroup, changed. Parked workers are woken for it. */
    void rerunStartHook() noexcept;
    /** Called by the hook: how many workers are currently in the device workgroup (set per worker index). */
    void noteWorkgroupJoined(int workerIndex, bool joined) noexcept;
    int workersInWorkgroup() const noexcept { return joinedCount.load(std::memory_order_relaxed); }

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

    void (*startHook)(void*, int) = nullptr;
    void* startHookCtx = nullptr;

    std::atomic<std::uint32_t> hookEpoch { 0 };
    std::array<std::atomic<bool>, maxThreads - 1> joinedFlags {};
    std::atomic<int> joinedCount { 0 };

    std::atomic<std::uint64_t> runs { 0 }, workerJobs { 0 };
    std::atomic<std::int64_t> worstWaitNs { 0 };
};

} // namespace delta
