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
   sums, routing, master, capture. Summation order stays fixed, so **output is bit-identical to the
   serial render**; this is the main test. Exception (stage B, 2026-12-15): the acoustics sink. With more than one thread its
   per-source work (Direct, Early, late send) is shared over the pool (`AcousticsSink::parallelBegin / parallelRender /
   parallelFinish`, delta-acoustics live 1.8.0); the shared late field and the mic mix stay serial in finish. One thread is
   bit-identical; with several the reverb output differs by float summation order only (about -140 dB), tested.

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
- Not done (stage 2): workgroup join (the worker start hook `setWorkerStartHook` is the place), Mac measurements.
  Not run on the Mac or with real plugins.

## Stage 2: Mac measurements (2026-12-09, branch `claude/project-thread-sqq9hy`, commit 78c799c)

Build: Release, JUCE 8.0.12, `-DDELTA_ACOUSTICS_DIR=delta-acoustics-main`. The macOS workgroup / time-constraint code in
`RenderPool.{h,cpp}` compiled without changes and without warnings; `delta-engine-tests`: all 181 test cases pass on the Mac.

Setup: a separate test engine (own socket and state copy, not the live `m1.sock`), Apple M2 Max (8 performance +
4 efficiency cores), Audient EVO16, 48 kHz. 83 instruments: the 11 M1 performers (leaders + IRCAM parts) and the 20 SM
string section instances (Kontakt 8), plugin sleep on, acoustics on (`compose`, 11 sources). Master muted. Scenarios:
idle (all asleep), 11 leaders with onsets 0.13 s apart, 11 leaders with all onsets in the same sample, 16 playing,
24 and 31 playing with same-sample onsets (notes 1.8 s, retriggered every 2 s). Each cell: 8 s of `engine.status`
polled every 0.25 s; before every cell the script waits until every instrument is asleep again. `workgroupWorkers`
was 7 (all created workers joined the device workgroup) throughout. Caveat: the live M1 engine and another session's
test engine were running on the same Mac (idle), so these are numbers on a shared machine.

Cells: mean cpuLoad / max / callback overruns in 8 s / worstWaitUs (longest wait of the audio thread for workers).
Columns: `threads` (audio thread included).

**Buffer 64** (acoustics on, 11 sources; cells: mean cpuLoad / max / overruns in 8 s / worstWaitUs)

| scenario | 1 | 2 | 4 | 6 | 8 |
|---|---|---|---|---|---|
| idle | 0.11 / 0.13 / 0 / 0 | 0.10 / 0.12 / 0 / 0 | 0.10 / 0.12 / 0 / 0 | 0.12 / 0.13 / 0 / 0 | 0.12 / 0.13 / 0 / 0 |
| tutti11 | 0.43 / 0.47 / 0 / 0 | 0.30 / 0.32 / 0 / 377 | 0.24 / 0.25 / 0 / 339 | 0.22 / 0.23 / 0 / 405 | 0.24 / 0.28 / 0 / 388 |
| tutti11same | 0.47 / 0.52 / 9 / 0 | 0.32 / 0.34 / 3 / 163 | 0.23 / 0.25 / 0 / 316 | 0.22 / 0.24 / 0 / 361 | 0.22 / 0.25 / 0 / 376 |
| play16 | 0.79 / 0.89 / 243 / 0 | 0.56 / 0.60 / 1 / 374 | 0.39 / 0.42 / 0 / 461 | 0.35 / 0.38 / 0 / 400 | 0.43 / 0.54 / 0 / 476 |
| play24same | 1.82 / 2.06 / 2172 / 0 | 1.09 / 1.25 / 1849 / 186 | 0.68 / 0.77 / 9 / 315 | 0.63 / 0.70 / 5 / 398 | 0.67 / 0.75 / 104 / 581 |
| play31same | 2.52 / 2.70 / 1730 / 0 | 1.72 / 1.83 / 2227 / 161 | 1.06 / 1.10 / 3272 / 303 | 0.98 / 1.06 / 2094 / 548 | 1.04 / 1.14 / 2722 / 698 |

acoustics share (ac_mean) per scenario at 1 / 6 / 8 threads: tutti11 0.09/0.10/0.11; play16 0.10/0.10/0.17; play24same 0.12/0.11/0.18; play31same 0.12/0.12/0.16

**Buffer 128** (acoustics on, 11 sources; cells: mean cpuLoad / max / overruns in 8 s / worstWaitUs)

| scenario | 1 | 2 | 4 | 6 | 8 |
|---|---|---|---|---|---|
| idle | 0.12 / 0.13 / 0 / 0 | 0.12 / 0.13 / 0 / 0 | 0.12 / 0.13 / 0 / 0 | 0.13 / 0.14 / 0 / 0 | 0.12 / 0.12 / 0 / 0 |
| tutti11 | 0.41 / 0.45 / 0 / 0 | 0.29 / 0.31 / 0 / 369 | 0.22 / 0.23 / 0 / 403 | 0.20 / 0.21 / 0 / 480 | 0.19 / 0.21 / 0 / 416 |
| tutti11same | 0.36 / 0.40 / 4 / 0 | 0.29 / 0.30 / 2 / 158 | 0.23 / 0.24 / 0 / 327 | 0.20 / 0.21 / 0 / 347 | 0.20 / 0.26 / 0 / 375 |
| play16 | 0.75 / 0.82 / 31 / 0 | 0.47 / 0.52 / 0 / 306 | 0.33 / 0.36 / 0 / 381 | 0.28 / 0.30 / 0 / 512 | 0.31 / 0.38 / 0 / 469 |
| play24same | 1.43 / 1.53 / 1265 / 0 | 0.81 / 0.88 / 34 / 220 | 0.56 / 0.63 / 3 / 288 | 0.49 / 0.52 / 0 / 286 | 0.54 / 0.62 / 1 / 396 |
| play31same | 2.40 / 2.55 / 900 / 0 | 1.32 / 1.42 / 1375 / 175 | 0.82 / 0.87 / 11 / 335 | 0.70 / 0.74 / 4 / 462 | 0.83 / 0.90 / 436 / 885 |

acoustics share (ac_mean) per scenario at 1 / 6 / 8 threads: tutti11 0.10/0.10/0.10; play16 0.09/0.09/0.13; play24same 0.10/0.10/0.16; play31same 0.12/0.11/0.18

Reading:

- Scaling is real but stops at about 6 threads. Plugin part of an 11-leader tutti (cpuLoad minus acoustics):
  b128 0.31 -> 0.10 at 6 threads (3x); 24 playing with same-sample onsets: b128 1.43 with 1265 overruns -> 0.49
  with none at 6 threads, b64 1.82 -> 0.63 (5 overruns). 16 playing at b64: 0.79 with 243 overruns -> 0.35, none.
- 8 threads is worse than 6 everywhere under load: the reverb (still serial on the audio thread) slows from 0.10-0.12
  to 0.16-0.18 of the buffer, worstWaitUs grows (up to 885 us at b128), overruns come back (play31 b128: 4 -> 436).
  With 7 workers + the audio thread all 8 performance cores are taken, and Kontakt's own aux threads (below), the
  live engine and the OS compete for them.
- Same-sample onsets cost no more than staggered ones once threads >= 4 (spikes are spread over cores).
- worstWaitUs of 300-500 us = the audio thread waiting for the slowest single job: one Kontakt SM instance (its
  convolver and KSP script) is the critical path, it cannot be split by us. Next serial floor: reverb about 0.10.
- 31 playing with same-sample onsets still overruns at b64 at any thread count (about 1.0); at b128 6 threads is
  borderline (0.70, 4 overruns in 8 s).

### Plugins: own multi-threading and hidden locks (stage 2, item 4)

- **Kontakt 8:** global preference `numCPUs_VST = 12` (`~/Library/Preferences/com.native-instruments.Kontakt 8.plist`,
  also `numCPUs = 12`; not stored in the instrument states). It is active inside our host: `sample` of the test
  engine shows 264 `AuxProcess #1..#11` threads (11 per Kontakt instance, 24 instances) doing Kontakt's
  `Convolver_FFTW::processBuffer`, while `BEngine::Process` on our render threads waits on their semaphores (small:
  about 2 % of render-thread samples at 6 threads, 24 playing). These threads are not in our workgroup.
  Not changed: it is the Owner's global Kontakt setting (Cubase/VEP use it too). Worth one A/B run with
  multiprocessor support off (`numCPUs_VST = 1`) only with the Owner's yes.
- **UVI Workstation:** no multi-core setting in the 117 UVI states (`uvi_state.py read`: only `AllowStreaming` /
  `Streaming`) nor in `UVIWorkstation.settings` / its plists. `sample`: 51 `ConvolutionWorkerThread`s all idle; one
  shared `StreamingThread`.
- **Hidden locks between instances:** none measurable. In the `sample` at 6 threads (24 playing) the only
  `__ulock_wait` on our workers is our own parked semaphore (`RenderPool::workerMain`, about 57 % of their time);
  lock waits under Kontakt or UVI frames: < 0.1 % of samples. Workers spend their busy time in
  `BEngine::Process` (Kontakt) and UVI render, the audio thread in the reverb and its own jobs.

### Kontakt multiprocessor A/B (2026-12-09, Owner's yes)

Kontakt `numCPUs_VST` set to 1 for the run (plist backed up), test engine restarted so Kontakt read it (process threads
430 -> 159: the `AuxProcess` threads are gone), same scenarios, then restored to 12 (`defaults read` = 12; only
Kontakt's own FFTW cache lines differ from the backup). mean cpuLoad / overruns in 8 s:

| scenario | MP 12, 1 thread | MP 1, 1 thread | MP 12, 6 threads | MP 1, 6 threads |
|---|---|---|---|---|
| b128 tutti11 | 0.41 / 0 | 0.38 / 0 | 0.20 / 0 | 0.20 / 0 |
| b128 play16 | 0.75 / 31 | 0.86 / 217 | 0.28 / 0 | 0.30 / 0 |
| b128 play24same | 1.43 / 1265 | 2.07 / 1004 | 0.49 / 0 | 0.55 / 0 |
| b64 tutti11 | 0.43 / 0 | 0.47 / 0 | 0.22 / 0 | 0.23 / 0 |
| b64 play16 | 0.79 / 243 | 1.13 / 3048 | 0.35 / 0 | 0.38 / 0 |
| b64 play24same | 1.82 / 2172 | 2.67 / 1676 | 0.63 / 5 | 0.69 / 5 |

Kontakt's own multiprocessing helps a lot on the serial path and still a little (about 5-10 %) at 6 threads; it does
not fight our workers. Keep it at 12 (also the Cubase/VEP setting). (The MP 12 columns come from the earlier runs the
same night; differences under about 0.03 are within run-to-run noise.)

### Recommendation (stage 3 decides)

Default `threads = 6` on this Mac (audio thread + 5 workers), i.e. `min(performance cores - 2, 6)` in general, so two
performance cores stay free for the serial reverb, Kontakt's aux threads and the OS. Keep buffer 128 as the live
default: with 6 threads it carries 24 playing instruments with same-sample onsets without overruns; b64 is safe up to
about 16 playing. Not measured: a real 8-thread run without other engines on the Mac, Kontakt multiprocessor off,
long runs (minutes) for rare overruns. Next serial bottleneck: acoustics (about 0.10 of the buffer).

Scripts and raw rows: `~/DELTA-Agent-Lab/multicore-test` on the Owner's Mac (`start.sh <buffer>`, `sweep2.sh`, `m.py`,
`play.py`, `thr.py`, `rows.jsonl`, `sample-b64-*.txt`).

### Kontakt multiprocessor A/B, same session (2026-12-12, Owner's yes)

PR #33 build (29f1c67), test engine (83 instruments, acoustics on, master muted), 6 threads. Kontakt `numCPUs_VST` 12
and 1 alternated in one session (plist backed up; process threads 423 with 12, 160 with 1). Two runs each, mean cpuLoad /
overruns in 8 s:

| scenario | MP 12 | MP 1 |
|---|---|---|
| b128 tutti11 | 0.18/0, 0.19/0 | 0.19/0, 0.19/0 |
| b128 play24same | 0.44/0, 0.50/0 | 0.44/0, 0.52/0 |
| b64 tutti11 | 0.22/0, 0.22/0 | 0.22/0, 0.22/0 |
| b64 play24same | 0.57/4, 0.64/8 | 0.58/4, 0.67/4 |

With 6 render threads Kontakt's own multiprocessing makes no measurable difference (within run-to-run noise). On the serial
path it helps a lot (2026-12-09 run above). Left at 12 (`defaults read` = 12 after the run), since Cubase/VEP share it.

### Device restart (sample-rate change), 2026-12-12

Switching the EVO16 to 44.1 kHz and back (CoreAudio nominal rate, from another process) stopped the audio of every engine on
the device (`running` false). JUCE did not restart the device itself. A new engine then hung in
`AudioDeviceCreateIOProcID` (inside coreaudiod) while a macOS dialog was open. After the Owner dealt with it, audio came
back: the live M1 (this build) was running again at 48 kHz / 128 with `workgroupWorkers` 5 at 6 threads, and a fresh engine
opened the device normally. So the rejoin after a device restart is still **not verified**: there was no clean restart to
observe. A sample-rate switch is not a usable test trigger. A test command that restarts the device inside the engine
(`deviceManager.restartLastAudioDevice()`) would be. Also seen: `engine.shutdown` replies ok, but the process with
plugins loaded did not exit within 8 s in any of the 4 runs (killed).

### Rejoin after `engine.audio.restart` (2026-12-12)

Build b2510db, test engine (83 instruments, buffer 128, acoustics on), threads 6. `workgroupWorkers` was 5 before.
`engine.audio.restart` was sent 3 times. Each time the reply showed `workgroupWorkers` 5, and 1 s later `running` was true,
48 kHz / 128, the anchor position was advancing and `workgroupWorkers` was still 5. Then play24same at 6 threads: mean
cpuLoad 0.44, 0 overruns, worstWaitUs 283, 32 220 jobs on workers. The workers rejoin the new device workgroup (a failed join
would lower the count). Build: 0 warnings, 182/182 tests. The live M1 was not touched.

### Scenario definitions (`multicore-test/play.py`)

- Test engine: 83 instruments loaded (piano, the 11 M1 performers with their IRCAM technique parts, 5 string sections of
  4 SM Kontakt instances each). Before every point the harness waits until all of them are asleep.
- `play.py` sends events straight to instrument tokens (no performer logic): per instrument CC11 = 90 and CC1 = 90, then
  **one note at a time** (no chords), velocity 80, held 1.8 s and retriggered every 2 s for 12 s; the measurement window is
  8 s of that. Fixed pitch per instrument, from Cb E2 (40) to the violin chamber C 81.
- `tutti11`: the 11 M1 leaders (V_Fl_1, V_Ob_1, V_Cl_1, V_Bn_1, V_Hn_1, V_Tbn_1, SM_Vn/Va/Vc/Cb_Solo, V_ASax_1),
  onsets staggered by 0.13 s per instrument. `tutti11same`: the same 11 with all onsets together.
- `play16`: those 11 + SM_En_Vln1, SM_Ch_A/B/C_Vln1, SM_En_Vln2 (staggered).
- `play24same`: + SM_Ch_A/B/C_Vln2, SM_En_Vla, SM_Ch_A/B/C_Vla, SM_En_Vc, all onsets together.
- `play31same`: all 31 tokens (+ SM_Ch_A/B/C_Vc, SM_En_Db, SM_Ch_A/B/C_Db), all onsets together.
- Awake during a point: the played instruments (11/16/24/31). The IRCAM technique parts get no events and stay asleep.
  The sleeping count itself is not logged by `m.py`.
- So "tutti" here is 11 single-line solo voices (one note each), not a full orchestral tutti with divisi or chords.

### Fast runs (2026-12-12, Owner: dense notes change CPU use completely)

Scenarios (`multicore-test/runs.py`, the same 24 tokens as `play24same`, all starting together, acoustics on, master
muted). Each token plays an up/down scale over one octave above its base note: legato (note length 1.3 × step),
velocity 70–100 random (seed 1), CC11 = CC1 = 90. Events are streamed in 1 s windows, because the pending buffer holds 8192
events.
- `run16`: 16ths at 140 bpm = 9.33 notes/s per token, 224 notes/s in all.
- `run32`: 32nds at 120 bpm = 16 notes/s per token, 384 notes/s (extreme case for winds and strings).
- `runchord`: `run16` with 2-note dyads (third) on the 13 string-section tokens (SM_En_/SM_Ch_), 345 notes/s.

Build 409f891 (PR #33), test engine with 83 instruments. 2 runs per point, both shown. Cells: mean cpuLoad / max / overruns
in 8 s / worstWaitUs.

| scenario | b128, 1 thread | b128, 6 threads | b64, 1 thread | b64, 6 threads |
|---|---|---|---|---|
| play24same | 1.15/1.25/1753/0, 1.44/1.53/1253/0 | 0.50/0.53/0/296, 0.49/0.51/0/276 | 1.67/1.83/2302/0, 1.96/2.18/2085/0 | 0.64/0.67/6/372, 0.63/0.67/7/513 |
| run16 | 1.97/2.06/1028/0 (×2) | 0.62/0.65/5/421, 0.63/0.66/6/617 | 2.59/2.79/1707/0, 2.59/2.76/1702/0 | 0.86/0.94/746/544, 0.87/0.95/775/644 |
| run32 | 2.38/2.49/906/0, 2.37/2.49/905/0 | 0.74/0.79/145/636, 0.75/0.78/136/583 | 3.16/3.29/1488/0, 3.13/3.28/1485/0 | 1.06/1.10/2574/621, 1.06/1.14/2593/668 |
| runchord | 2.33/2.44/919/0, 2.34/2.42/920/0 | 0.79/0.84/164/677, 0.80/0.85/157/787 | 3.11/3.28/1491/0, 3.10/3.33/1490/0 | 1.14/1.20/3216/581, 1.14/1.23/3191/642 |

How the notes were counted: a second connection subscribed to `played` and counted the noteOns delivered to each token.
`pendingOverflow`, `fifoOverflow` and `staleEvents` stayed 0 in every point, and `lateEvents` rose by only 2–34. Wherever
cpuLoad stayed below 1, every scheduled note was delivered (e.g. b128 / 6 threads: 2688, 4608 and 4144 of 2688, 4608 and
4144). Where cpuLoad > 1 (all 1-thread points, b64 / 6 threads run32 and runchord), 900–3350 notes were still missing when
counting stopped, the same number for every token. The overloaded engine renders slower than real time (its sample clock
falls behind the wall clock), so the end of the run had not played yet. The engine drops none, but the music would be late
and crackling. What happens to voices inside the plugins (voice stealing) is not measured.

Reading: dense runs cost much more than sustained notes. At b128 / 6 threads: play24same 0.50 → run16 0.62 (5–6 overruns)
→ run32 0.75 and runchord 0.80, with 136–164 overruns in 8 s (audible). At b64 / 6 threads even `run16` overruns
(about 750 in 8 s). 24 voices of fast runs therefore need b128 and 6 threads, and 32nds or string dyads exceed even that.

## CC smoke test (2026-12-12, run of docs/SMOKE_CC_TEST_DESIGN.md)

Build 1873a73 (PR #33), test engine on its own socket (83 instruments, 24 playing, acoustics on, master muted), the live
M1 untouched. Scripts in `~/DELTA-Agent-Lab/multicore-test`: `gate.py` -> `cc_gate.json`, `smoke.py` (one cell),
`smokerun.sh`, rows `rows-smoke.jsonl` and `rows-real.jsonl`.

**Gate (section 5, steps 1–3; step 4, the audio probe, not run).** Static: UVI `SignalConnection` and `windCC` / `vibratoCC`.
Delivery: every CC once with `played` subscribed. Readback: Kontakt script knobs via `instrument.params.get`. Kontakt
updates the knob's text, not always its float value.
- AS winds / brass (UVI): 23–26 CCs pass. Not mapped in the state (removed): CC22 on Ob, Cl, Bn, Tbn and ASax; CC23 and
  CC30 on Tbn; CC30 on ASax; CC112 on Fl, Ob, Cl and Bn.
- SM solo and sections: all 16 candidates pass delivery and readback: 11, 1, 5, 19, 21–24, 26–28, 33, 90–93.
  CC92 / 93 and CC90–93 outside the violin move the knob but were inert in sound on 2026-12-08 (bars at zero). They are
  sent anyway, on the Owner's request, with `"source":"timbre"`.
- Sleep: `sleeping` stayed 59 of 83 in every cell, so only the 24 playing instruments woke.

**Levels.** C0 = no CCs (CC11 = 90 and CC1 = 64 set once before the notes). R = the Owner's realistic profile: CC11 / CC1 / CC7 on
a 10 ms grid; winds also vibrato CC28–31 at 20 Hz; SM also CC19 vibrato rate, CC26 / 28 attack at 20 Hz, CC22 overtones
as 0.4 s episodes every 3–5 s, and CC90 / 91 ± 8 at 20 Hz; 6 200 CC events/s in all. C1 = CC11 + CC1 + pitch bend.
C2 = every CC that passed the gate, by class E 200 Hz / A 50 Hz / T 25 Hz, plus pitch bend 100 Hz: 18–21 CCs per instrument,
20 400 events/s. C3 = C2 + mics CC18 and 109–112. "C2 winds only" / "C2 SM only" = C2 on one family, none on the other.
**pendingOverflow, fifoOverflow, queue_full, lateEvents and staleEvents were 0 in every cell**, as were the `nonFinite`
counters. Every event arrived on time, so these are CPU results only.

**Scenarios** (24 play24same tokens, all starting together): `ramp10` = long notes, then from 6 s an accelerando
(exponential in the inter-onset interval) to 10 notes/s at 18 s, held to 24 s. `burst10` = 3 × (4 s long notes, 4 s at
10 n/s). `split10` = two halves of 12 playing at once (alternate tokens, winds and strings in both): A as `ramp10`, B the
reverse (10 n/s, slowing from 6 s, long notes from 18 s). `split10b` = the same with the halves swapped. The Owner calls
10 n/s the realistic maximum; `ramp`, `burst`, `run32` and `runchord` go to 16 n/s and are upper bounds only. `run16` =
9.3 n/s. A first `split10b` ran at 16 n/s by a script bug; it was re-run, and the wrong rows are kept as `split16b`.

**Buffer 128, 6 threads** (mean cpuLoad / max / overruns per 8 s; mean of 2 runs)

| scenario | C0 | R | C1 | C2 | C2 winds only | C2 SM only | C3 |
|---|---|---|---|---|---|---|---|
| play24same | 0.51 / 0.55 / 0 | 0.58 / 0.64 / 18 | – | 0.74 / 0.83 / 340 | 0.64 / 0.71 / 17 | 0.58 / 0.65 / 35 | – |
| run16 | 0.64 / 0.68 / 17 | 0.74 / 0.80 / 153 | 0.74 / 0.81 / 84 | 0.93 / 1.02 / 820 | 0.81 / 0.90 / 294 | 0.74 / 0.79 / 260 | 0.96 / 1.05 / 961 |
| ramp10 | 0.53 / 0.70 / 6 | 0.66 / 0.80 / 85 | – | 0.83 / 1.02 / 530 | – | – | – |
| burst10 | 0.57 / 0.70 / 20 | 0.67 / 0.81 / 102 | – | 0.84 / 1.00 / 547 | – | – | – |
| split10 | 0.53 / 0.66 / 0 | 0.65 / 0.71 / 51 | – | 0.82 / 0.92 / 465 | – | – | – |
| split10b | 0.53 / 0.71 / 1 | 0.65 / 0.80 / 59 | – | 0.82 / 1.00 / 476 | – | – | – |
| ramp | 0.61 / 0.83 / 48 | 0.70 / 0.93 / 191 | – | 0.89 / 1.17 / 806 | – | – | – |
| burst | 0.64 / 0.83 / 81 | 0.73 / 0.93 / 269 | – | 0.93 / 1.19 / 995 | – | – | – |
| run32 | 0.77 / 0.84 / 172 | – | – | 1.06 / 1.19 / 1626 | – | – | – |
| runchord | 0.82 / 0.88 / 168 | – | – | 1.14 / 1.24 / 2165 | – | – | – |

**Buffer 128, 1 thread** (mean cpuLoad / max / overruns per 8 s; mean of 2 runs)

| scenario | C0 | R | C1 | C2 | C2 winds only | C2 SM only | C3 |
|---|---|---|---|---|---|---|---|
| play24same | 1.51 / 1.68 / 2999 | 1.82 / 2.02 / 3000 | – | 2.64 / 2.94 / 3000 | – | – | – |
| run16 | 2.04 / 2.17 / 3000 | 2.38 / 2.60 / 3001 | – | 3.18 / 3.46 / 3000 | – | – | – |
| ramp10 | 1.72 / 2.18 / 2998 | 2.10 / 2.59 / 3000 | – | – | – | – | – |
| split10 | 1.72 / 2.16 / 3000 | 2.13 / 2.59 / 3000 | – | – | – | – | – |
| run32 | 2.45 / 2.68 / 3000 | – | – | 3.57 / 3.93 / 2999 | – | – | – |

**Buffer 64, 6 threads** (mean cpuLoad / max / overruns per 8 s; mean of 2 runs)

| scenario | C0 | R | C1 | C2 | C2 winds only | C2 SM only | C3 |
|---|---|---|---|---|---|---|---|
| play24same | 0.64 / 0.69 / 6 | 0.80 / 0.90 / 901 | – | 1.16 / 1.35 / 3853 | – | – | – |
| run16 | 0.88 / 0.97 / 870 | 1.05 / 1.18 / 2973 | – | 1.37 / 1.54 / 5736 | – | – | – |
| ramp10 | 0.71 / 1.01 / 289 | 0.93 / 1.20 / 1815 | – | – | – | – | – |
| burst10 | 0.78 / 0.99 / 554 | 0.94 / 1.16 / 1845 | – | – | – | – | – |
| ramp | 0.84 / 1.13 / 1290 | 1.01 / 1.32 / 2554 | – | 1.33 / 1.69 / 4903 | – | – | – |
| burst | 0.88 / 1.16 / 1854 | 1.05 / 1.34 / 2994 | – | 1.38 / 1.68 / 4988 | – | – | – |
| run32 | 1.05 / 1.14 / 3535 | – | – | 1.51 / 1.69 / 5991 | – | – | – |

**Per 2 s window, buffer 128, 6 threads, run 1** (notes/s per instrument: cpuLoad / overruns in 2 s)

- `ramp10-C0`: 0-2 s: 0.5 n/s 0.44/0 · 2-4 s: 0.5 n/s 0.44/0 · 4-6 s: 0.5 n/s 0.44/0 · 6-8 s: 0.5 n/s 0.43/0 · 8-10 s: 1.0 n/s 0.44/0 · 10-12 s: 2.0 n/s 0.48/0 · 12-14 s: 2.5 n/s 0.50/0 · 14-16 s: 4.5 n/s 0.49/0 · 16-18 s: 8.0 n/s 0.55/0 · 18-20 s: 10.0 n/s 0.58/3 · 20-22 s: 10.0 n/s 0.58/1 · 22-24 s: 10.0 n/s 0.59/3
- `ramp10-CR`: 0-2 s: 0.5 n/s 0.58/0 · 2-4 s: 0.5 n/s 0.59/1 · 4-6 s: 0.5 n/s 0.60/4 · 6-8 s: 0.5 n/s 0.61/4 · 8-10 s: 1.0 n/s 0.60/6 · 10-12 s: 2.0 n/s 0.62/14 · 12-14 s: 2.5 n/s 0.63/20 · 14-16 s: 4.5 n/s 0.68/21 · 16-18 s: 8.0 n/s 0.72/37 · 18-20 s: 10.0 n/s 0.75/42 · 20-22 s: 10.0 n/s 0.75/33 · 22-24 s: 10.0 n/s 0.76/40
- `ramp10-C2`: 0-2 s: 0.5 n/s 0.74/67 · 2-4 s: 0.5 n/s 0.74/67 · 4-6 s: 0.5 n/s 0.73/69 · 6-8 s: 0.5 n/s 0.74/61 · 8-10 s: 1.0 n/s 0.76/86 · 10-12 s: 2.0 n/s 0.78/83 · 12-14 s: 2.5 n/s 0.81/96 · 14-16 s: 4.5 n/s 0.84/165 · 16-18 s: 8.0 n/s 0.89/150 · 18-20 s: 10.0 n/s 0.94/180 · 20-22 s: 10.0 n/s 0.94/172 · 22-24 s: 10.0 n/s 0.92/176
- `split10-C0`: 0-2 s: A0.5/B10.0 n/s 0.51/0 · 2-4 s: A0.5/B10.0 n/s 0.51/0 · 4-6 s: A0.5/B10.5 n/s 0.51/0 · 6-8 s: A0.5/B7.5 n/s 0.49/0 · 8-10 s: A1.0/B5.0 n/s 0.49/0 · 10-12 s: A2.0/B3.0 n/s 0.47/0 · 12-14 s: A2.5/B2.0 n/s 0.47/0 · 14-16 s: A4.5/B1.0 n/s 0.47/0 · 16-18 s: A8.0/B1.0 n/s 0.50/0 · 18-20 s: A10.0/B0.5 n/s 0.50/0 · 20-22 s: A10.0/B0.5 n/s 0.49/0 · 22-24 s: A10.0/B0.5 n/s 0.51/0
- `split10-CR`: 0-2 s: A0.5/B10.0 n/s 0.65/22 · 2-4 s: A0.5/B10.0 n/s 0.65/27 · 4-6 s: A0.5/B10.5 n/s 0.68/14 · 6-8 s: A0.5/B7.5 n/s 0.65/12 · 8-10 s: A1.0/B5.0 n/s 0.66/8 · 10-12 s: A2.0/B3.0 n/s 0.61/10 · 12-14 s: A2.5/B2.0 n/s 0.63/9 · 14-16 s: A4.5/B1.0 n/s 0.64/6 · 16-18 s: A8.0/B1.0 n/s 0.64/6 · 18-20 s: A10.0/B0.5 n/s 0.67/13 · 20-22 s: A10.0/B0.5 n/s 0.65/9 · 22-24 s: A10.0/B0.5 n/s 0.65/14
- `split10-C2`: 0-2 s: A0.5/B10.0 n/s 0.84/98 · 2-4 s: A0.5/B10.0 n/s 0.85/119 · 4-6 s: A0.5/B10.5 n/s 0.85/110 · 6-8 s: A0.5/B7.5 n/s 0.83/101 · 8-10 s: A1.0/B5.0 n/s 0.80/93 · 10-12 s: A2.0/B3.0 n/s 0.78/105 · 12-14 s: A2.5/B2.0 n/s 0.80/89 · 14-16 s: A4.5/B1.0 n/s 0.81/91 · 16-18 s: A8.0/B1.0 n/s 0.81/107 · 18-20 s: A10.0/B0.5 n/s 0.83/118 · 20-22 s: A10.0/B0.5 n/s 0.82/97 · 22-24 s: A10.0/B0.5 n/s 0.84/94
- `burst10-CR`: 0-2 s: 0.5 n/s 0.58/2 · 2-4 s: 0.5 n/s 0.57/4 · 4-6 s: 10.0 n/s 0.74/44 · 6-8 s: 10.0 n/s 0.75/35 · 8-10 s: 0.5 n/s 0.60/0 · 10-12 s: 0.5 n/s 0.61/4 · 12-14 s: 10.0 n/s 0.74/42 · 14-16 s: 10.0 n/s 0.77/43 · 16-18 s: 0.5 n/s 0.57/1 · 18-20 s: 0.5 n/s 0.57/2 · 20-22 s: 10.0 n/s 0.76/46 · 22-24 s: 10.0 n/s 0.76/39

**Reading.**
- Main real-life result, R at 6 threads, b128, up to 10 n/s: split10 0.65 (max 0.71–0.80), ramp10 0.66, burst10 0.67,
  against 0.53–0.57 without CCs. That is +0.10–0.13, but **50–100 overruns per 8 s**. C0 is at 0–20 overruns.
- Overruns at a mean of only 0.65: with CCs, `worstWaitUs` rises from about 470 us to about 1 050 us (C2: 1 170 us), so
  single instruments take longer per block. The audio thread waits on that slowest job, and the critical path, not the
  average, causes the overruns.
- C2 (everything) costs +0.29 at every note density. With C2 even long notes overrun (340 per 8 s).
- By family (run16, C2): winds only +0.17 from 6 400 CC/s (7 UVI instruments); SM only +0.10 from 14 000 CC/s
  (17 Kontakt instruments). Per event the AS VWinds / VBrass models cost about 4× what SM does.
- Note density: without CCs, 10 n/s costs +0.05–0.10 over long notes. The density and the CC load add up.
- 1 thread is overloaded everywhere (1.5–3.6). At b64 even C0 overruns as soon as notes are fast, and R overruns
  everywhere: **b64 is not usable with CC modulation**.
- Not measured: what each CC does to the sound (step 4), the `performer.events.schedule` fan-out row and the
  sender-free `ps` share per family.

## Buffers 256 / 512, Kontakt multiprocessing, and where the b128 overruns come from (2026-12-12)

Same test engine and scenarios as the CC smoke test (83 instruments, 24 playing, acoustics on, notes up to 10 n/s, C0 = no CC
modulation, R = the realistic CC profile). Mean cpuLoad / overruns per cell (one cell = about 24 s of playing; mean of 2 runs).
Kontakt `numCPUs_VST` stayed 12 (the Owner's setting) for all of it; it was not changed in this session.

| buffer, threads | play24same C0 / R | split10 C0 / R | ramp10 C0 / R | burst10 C0 / R |
|---|---|---|---|---|
| 128, 6 | 0.51 / 0.58 (0 / 18) | 0.53 / 0.65 (0 / 160) | 0.53 / 0.66 (18 / 250) | 0.57 / 0.67 (57 / 300) |
| 256, 6 | 0.40 / 0.48 (0 / 0) | 0.46 / 0.53 (0 / 0) | 0.47 / 0.53 (0 / 0) | 0.47 / 0.54 (0 / 2.5) |
| 512, 6 | 0.33 / 0.40 (0 / 0) | 0.39 / 0.45 (0 / 0) | 0.39 / 0.45 (0 / 0) | 0.40 / 0.46 (0 / 0) |
| 128, 1 | 1.51 / 1.82 | 1.72 / 2.13 | 1.72 / 2.10 | – |
| 256, 1 | 1.13 / 1.52 | 1.43 / 1.77 | 1.42 / 1.75 | 1.45 / 1.78 |
| 512, 1 | 0.93 / 1.28 | 1.22 / 1.48 | 1.23 / 1.49 | 1.26 / 1.50 |

(b128 overrun counts converted to the same 24 s cell; every 1-thread cell overruns continuously.)

- **Buffer 256 with 6 threads carries the realistic case with no overruns** (2 of 4 cells had 1 and 4 in 24 s), 512 with
  none at all and a mean of 0.45.
- **"One engine thread, Kontakt spreads itself over all cores" (threads 1, `numCPUs_VST` 12) does not work at any buffer:**
  1.2–1.5 even at 512. Kontakt's multiprocessing only parallelises voices inside each Kontakt instance; the UVI instances,
  the other Kontakt instances and the reverb still run one after another on the audio thread. The 2026-12-09 and
  morning A/B (above) showed Kontakt MP off is worse at 1 thread and equal at 6, so 12 stays.

### Diagnostic trace at b128, 6 threads (local diagnostic build, not committed)

A local build (worktree `delta-engine-diag`, branch `diag-trace-tmp`, never pushed) records every render job (instrument,
worker, start, end) and every callback (render span, acoustics span, total). Analysis script: `multicore-test/diag/ana.py`,
traces in `multicore-test/diag/`. About 9 500 busy callbacks per cell; budget 2 667 us.

| cell | overruns | total p50 / p99 | render p99 | acoustics p50 / p99 | longest job p99 | sum of jobs / 6, p99 |
|---|---|---|---|---|---|---|
| split10 C0 | 0 | 1 489 / 1 945 | 1 638 | 271 / 304 | 987 | 1 510 |
| split10 R | 192 | 1 659 / 2 857 | 2 503 | 274 / 315 | 1 338 | 2 223 |
| ramp10 R | 227 | 1 696 / 2 889 | 2 532 | 274 / 335 | 1 361 | 2 284 |
| burst10 R | 288 | 1 708 / 3 257 | 2 904 | 272 / 764 | 1 393 | 2 737 |
| play24same R | 22 | 1 456 / 2 405 | 2 094 | 267 / 305 | 1 251 | 1 842 |
| split10 C2 | 1 438 | 2 031 / 3 799 | 3 366 | 276 / 832 | 2 061 | 2 982 |

- **The overruns are a throughput limit, not one slow instrument.** In the overrunning callbacks of split10 R the render
  phase takes 2 568 us on average; the longest single job only 1 225 us, the sum of all jobs divided by 6 threads 2 223 us.
  In none of the R overruns did one job take 80 % of the render phase (C2: 25 of 1 438). This corrects the earlier reading
  above ("critical path, not the average"): `worstWaitUs` grows because every job is longer, not because one job dominates.
- **Composition (split10 R, mean job time per callback 7.9 ms over 6 threads):** the 12 SM section instances 73 %
  (about 430 us each per block), the 7 AS wind models 20 %, the 5 SM solo instances 7 %. The R profile adds 1.2 ms of job time per
  callback over C0: AS winds 0.97 -> 1.60 ms (+65 %), SM sections 5.17 -> 5.74 ms (+11 %), SM solo unchanged.
- **The AS wind models have heavy blocks:** without CCs the horn takes more than 3 × its median exactly every 16 callbacks
  (2 048 samples, an internal block size of the model); with CCs about every 17–20 callbacks, the rate of the 20 Hz
  vibrato CCs. In the R overruns the slowest job is mostly a wind (Hn, Fl, Bn, Cl, Ob). SM instances have almost no spikes;
  they are just big.
- **Acoustics** runs serially after the render, 270 us median (10 % of the budget), up to 760–880 us at p99 in bursts.
- **Job order cannot fix it.** The engine already starts the longest jobs first (smoothed cost); a simulation with the same
  job times gives the same overruns as recorded (185). An oracle that knows each block's exact times would leave 82, and a
  perfect split of the work across 6 threads 60. Removing the acoustics from the audio thread's critical path would leave
  62 of 192 (split10 R), 59 of 227 (ramp10 R), 157 of 288 (burst10 R).
- **Threads 7 / 8** (normal #33 build, split10 R, 2 runs): 6 threads 182–195, 7 threads 123–144, 8 threads 333–346
  overruns per cell. The Mac has 8 performance cores; with 8 render threads Kontakt's aux threads and the reverb
  compete for them.

**Conclusion.** At 128 samples the realistic load for 24 playing instruments (about 1.2 ms of plugin time per 2.67 ms per thread on
average, 2.2 ms in the worst blocks) is too close to the limit: the overruns come from blocks where every instrument costs
more at once (wind model heavy blocks and CC bursts on top of the SM sections), not from one instrument or from
scheduling. 256 samples removes them at 6 threads. At 128 the options are, by measured effect: 7 threads (about −30 %),
reverb overlapped with or moved off the audio thread's end-of-block path (up to −70 % in the trace estimate; needs design,
for example one block of latency for the reverb), and lighter CC streams to the AS wind models (their CCs cost most per
event).
