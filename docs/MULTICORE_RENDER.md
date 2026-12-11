# Multi-core render: design (2026-12-08, option A accepted by the Owner 2026-12-08)

## Problem

`Engine::renderChunk` calls `processBlock` of every awake instrument one after another on the device's audio thread.
One core does all the work; the Mac (M2 Max: 8 performance + 4 efficiency cores) is idle otherwise. Measured limits
(`docs/LOAD_SCALE.md`, `docs/CPU_LOAD.md`, `docs/PLUGIN_SLEEP.md`): about 12 playing performers at buffer 64, tutti of
11 leaders = 0.42 of the buffer time with plugin sleep on, of which the reverb is about 0.11. Simultaneous note onsets
make spikes that add up because the instruments are serial. This is an architecture limit, not the CPU's.

## Options considered

| option | verdict |
|---|---|
| **A. Worker threads in the device's audio workgroup, same process** | **Recommended.** Smallest change, what every DAW does, keeps one process, zero-copy buffers, plugin windows and state untouched. |
| B. One process per performer / group (VEP, Bitwig sandbox) | Gives crash isolation, but needs shared-memory audio, cross-process wake-ups and workgroups, proxied windows, state and commands. It is plan milestone M7 (plugin isolation), not a CPU fix. A keeps the door open: the job unit below is the future process boundary. |
| C. Render-ahead for sequenced parts (Cubase ASIO-Guard, Reaper anticipative FX) | Largest gain for playback (big blocks, no deadline), but two render paths, delayed parameter changes and live parts still need A. Later step, on top of A. |
| D. GCD / `dispatch_apply`, `std::async`, a larger buffer only | Not real-time safe (allocation, no deadline scheduling) / raises live latency. Rejected. |

## Design (option A)

Render stages inside one chunk:

1. **Serial, audio thread (unchanged):** drain FIFO, snapshot `live[]`, wake/defer, route due events to each
   instrument's `MidiBuffer`. Build the job list: indices of awake instruments (fixed array, no allocation).
2. **Parallel:** job = one instrument: `renderBlock` (plugin, NaN guard, trim) + `updateSleep`. Everything a job
   touches is owned by that instrument (scratch buffer, MIDI buffer, sleep state) or is an atomic counter.
3. **Serial, audio thread (unchanged order):** latency probe per slot (it has shared `armed[]` state), mix-group
   sums, routing, acoustics sink, master, capture. Summation order stays fixed, so **output is bit-identical to the
   serial render**; this is the main test.

Pool:

- `RenderPool`, created in `prepare` (message thread), `N-1` workers + the audio thread itself takes jobs. Default
  `N = min(performance cores, 8)`; command `engine.render.threads.set {threads}` and `engine.status.render`
  (`threads`, per-chunk parallel time, worst job, wake latency). `threads = 1` is exactly today's serial path
  (fallback and A/B reference).
- Dispatch: jobs sorted by each instrument's smoothed render time (longest first, insertion into a fixed array), one
  `std::atomic<int>` cursor, `fetch_add` to claim. Completion: atomic remaining-counter; the audio thread works on
  jobs too, then spins briefly (bounded, `yield`-free pause loop) for stragglers.
- Wake-up: workers park on a semaphore (`dispatch_semaphore` / mach semaphore, signal is safe on the audio thread);
  after a chunk they spin for a short, bounded time before parking again so consecutive chunks do not pay a wake-up.
  No mutex, no condition variable, no allocation on any render thread. Jobs skipped when `awake <= 1`.
- Priority: workers are real-time threads that **join the device's `os_workgroup`** (JUCE 8:
  `AudioIODevice::getWorkgroup()`, `AudioWorkgroup::join(WorkgroupToken&)` on the worker itself,
  `Thread::startRealtimeThread`). Re-join when the device or its workgroup changes (`audioDeviceAboutToStart`). Without
  a device (tests, Linux) they are plain threads.
- `ScopedNoDenormals` on every worker. The zero-allocation test gains a multi-thread variant; a ThreadSanitizer build
  option (`DELTA_TSAN`) runs the render tests.

Plugins: hosts are allowed to call `processBlock` of different instances concurrently (VST3/AU rule; Kontakt and UVI
run this way in every DAW). Their own multi-core options must be off inside our host (Kontakt "Multiprocessor
support", UVI multi-thread): check the saved states. Unknown until run on the Mac: hidden locks between instances of
one vendor (shared sample pool / streaming).

Not in this stage: parallel acoustics. After stage A the reverb (serial, about 0.018 + 0.008 per source at buffer 64)
becomes the largest serial part (Amdahl); splitting it per source belongs to delta-acoustics and is decided on
measurements.

## Stages

1. `RenderPool` + parallel stage, plain threads, tests on fake instruments: bit-identity serial vs 2/4/8 threads, zero
   allocation, TSan, sleep and mix-group tests unchanged. (Sonnet)
2. Workgroup join + status counters; measurement on the Owner's Mac with `cpu-report` scripts at buffers 64 and 128:
   serial vs 2/4/8 threads, idle, 11-leader tutti, same-sample onsets, 16 to 32 playing performers. (Sonnet, runs on Haiku)
3. Decision on measurements: default thread count, then acoustics per source or render-ahead.

Expected (estimate, not measured): plugin part of the callback divided by 4 to 6 on 8 performance cores; onset spikes
divided likewise. The callback then costs roughly reverb + the slowest few instruments.

## Stage 1: implemented (2026-12-08, branch `claude/project-thread-vg94hs`)

- `src/core/RenderPool.{h,cpp}`: `run(fn, ctx, numJobs)`. One 64-bit ticket word (epoch | job count | next job) is
  claimed by CAS, so a late worker can never run a job of a later chunk with an earlier function. Workers spin 300 us
  after their last job, then park on a `std::counting_semaphore`; the audio thread wakes only parked workers. No mutex,
  condition variable or allocation on the audio thread or in a worker.
- `Engine::renderChunk`: pass 1 is now 1a (serial: list awake instruments), 1b (parallel: `renderBlock` + NaN guard +
  `updateSleep`, jobs sorted by smoothed cost, longest first, only while `threads > 1`) and 1c (serial, slot order:
  sleep count, latency probe, output pointers). Everything after it is unchanged.
- Default `threads = 1` (today's serial path, no timing, no sort). The default for the app is decided in stage 3 on
  measurements. `engine.render.threads.set {threads}` and `engine.status.render` (`threads`, `parallelRuns`,
  `jobsOnWorkers`, `worstWaitUs`), see `contracts/engine-protocol-v0.md`.
- Tests `tests/RenderPoolTests.cpp`: every job once (1/2/4/8 threads), parked workers wake again, output bit-identical
  for 1/2/4/8 threads (24 instruments, mix-group followers, sleep on and off, blocks 64/128/37), zero allocations on
  every thread, the command. ThreadSanitizer build: `cmake -B build-tsan -DDELTA_TSAN=ON`.
- Stage 2 (code written, not yet run on the Mac): `src/core/WorkgroupJoiner.h` joins each worker to
  `AudioIODevice::getWorkgroup()` from the worker start hook (`thread_local` token, so it leaves on the same thread).
  `RenderPool::rerunStartHook()` makes workers rejoin (parked ones are woken) when the device restarts.
  `engine.status.render` gains `workersInWorkgroup`. Linux builds have no workgroup, so it stays 0 there.
- Still open: Mac build and measurements (cpu-report), the default thread count, Kontakt/UVI own multithreading.
  Not run on the Mac or with real plugins.
