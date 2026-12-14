> Measurements of the plain workgroup-join build (PR #34, no real-time policy for workers). Kept for the A/B against this PR: at b64 / 6 threads / play24same #34 gave 47-50 overloads, this PR 4-10.

# Multi-core render, stage 2 (PR #34, audio workgroup join): Mac measurements

Date: 2026-12-12 (00:40–01:50 CET). Branch `claude/project-thread-oeekuq` at b226cbf, measured unchanged.
Mac Studio M2 Max (8 performance + 4 efficiency cores), Audient EVO16, 48 kHz. Only things that were actually run are reported.

## 1. Build and tests

- Release build with acoustics (`-DDELTA_WITH_ACOUSTICS=ON -DDELTA_ACOUSTICS_DIR=delta-acoustics-main` at 03350b7, JUCE 8.0.12):
  **0 warnings, 0 errors**. The JUCE 8.0.12 API (`AudioIODevice::getWorkgroup`, `AudioWorkgroup::join`, `WorkgroupToken`) compiled as is; no fix needed.
- `delta-engine-tests`: **182/182 test cases passed** (1 908 554 assertions).

## 2. Workgroup join (`engine.status.render.workersInWorkgroup`)

Separate test engine (own socket, not the live M1), 83 instruments (11 M1 performers + 5 string sections), buffer 128.
`engine.render.threads.set` stepped up from a fresh start:

| threads | 1 | 2 | 4 | 6 | 8 |
|---|---|---|---|---|---|
| workersInWorkgroup | 0 | 1 | 3 | 5 | 7 |

So the join works: every started worker is in the device workgroup (= threads − 1).
Note: when `threads` is lowered again the value stays at the highest count (7 in all sweep rows below). Workers that
are parked stay joined; the field counts joined workers, not active ones. The contract text should say so.

**Not run: rejoin after an audio device restart.** The engine has no command to change the buffer at run time, and the
CoreAudio buffer size is per process (another process reads 512 while the engines run at 128), so it cannot be changed from
outside. The only external trigger is a nominal sample-rate change of the EVO16 (48 → 44.1 → 48 kHz). That would restart
every engine on the device, the live M1 included, and the Mac's permission check blocked it. Covered only by the unit test
for `RenderPool::rerunStartHook()` (passes on the Mac). Open item: an Owner-approved sample-rate toggle, or a
`engine.device.restart` test command.

## 3. CPU measurements

Harness: `~/DELTA-Agent-Lab/multicore-test` (`start.sh <buffer>`, `sweep4.sh <buffer> <on|off>`, `m.py`, `play.py`), same
scenarios as stage 1/2 (cpu-report method). Before every point: all instruments asleep. Notes held 1.8 s, retriggered every
2 s; `same` = all onsets together. Master muted. `cpuLoad` = callback time / buffer time. Overruns = callbacks longer than
the buffer within 8 s. `worstWaitUs` = longest wait of the audio thread for the slowest job. Background: live M1 engine idle
(about 5 % of one core), no DAW running. Raw rows: `rows-wg.jsonl` (120 rows), log `run-wg-all.log`.

Cells: mean cpuLoad / max / overruns in 8 s / worstWaitUs.

**Buffer 128, acoustics on** (mean cpuLoad / max / overruns in 8 s / worstWaitUs; wg = workersInWorkgroup)

| scenario | 1 | 2 | 4 | 6 | 8 |
|---|---|---|---|---|---|
| idle | 0.09 / 0.11 / 0 / 0 | 0.10 / 0.12 / 0 / 0 | 0.12 / 0.13 / 0 / 0 | 0.11 / 0.12 / 0 / 0 | 0.10 / 0.12 / 0 / 0 |
| tutti11 | 0.36 / 0.40 / 0 / 0 | 0.30 / 0.32 / 0 / 353 | 0.24 / 0.41 / 0 / 1326 | 0.22 / 0.24 / 0 / 530 | 0.24 / 0.27 / 0 / 655 |
| tutti11same | 0.36 / 0.41 / 4 / 0 | 0.30 / 0.33 / 0 / 390 | 0.24 / 0.26 / 0 / 393 | 0.21 / 0.24 / 0 / 590 | 0.21 / 0.25 / 0 / 682 |
| play16 | 0.65 / 0.71 / 0 / 0 | 0.51 / 0.56 / 0 / 394 | 0.37 / 0.39 / 0 / 451 | 0.31 / 0.34 / 0 / 489 | 0.32 / 0.50 / 1 / 23410 |
| play24same | 1.30 / 1.39 / 1423 / 0 | 0.89 / 0.96 / 204 / 202 | 0.64 / 0.69 / 23 / 10167 | 0.56 / 0.59 / 0 / 411 | 0.56 / 0.60 / 3 / 753 |
| play31same | 1.96 / 2.15 / 1038 / 0 | 1.25 / 1.31 / 1501 / 407 | 0.89 / 0.94 / 106 / 286 | 0.83 / 0.91 / 41 / 1034 | 0.79 / 0.84 / 19 / 728 |


**Buffer 128, acoustics off** (mean cpuLoad / max / overruns in 8 s / worstWaitUs; wg = workersInWorkgroup)

| scenario | 1 | 2 | 4 | 6 | 8 |
|---|---|---|---|---|---|
| idle | 0.01 / 0.01 / 0 / 0 | 0.01 / 0.01 / 0 / 0 | 0.01 / 0.01 / 0 / 0 | 0.01 / 0.01 / 0 / 0 | 0.01 / 0.01 / 0 / 0 |
| tutti11 | 0.29 / 0.32 / 0 / 0 | 0.18 / 0.21 / 0 / 428 | 0.12 / 0.13 / 0 / 392 | 0.10 / 0.11 / 0 / 485 | 0.10 / 0.12 / 0 / 675 |
| tutti11same | 0.30 / 0.36 / 4 / 0 | 0.19 / 0.22 / 0 / 190 | 0.12 / 0.15 / 0 / 286 | 0.10 / 0.12 / 0 / 790 | 0.10 / 0.15 / 0 / 1105 |
| play16 | 0.65 / 0.75 / 0 / 0 | 0.41 / 0.45 / 0 / 348 | 0.27 / 0.30 / 0 / 423 | 0.21 / 0.25 / 0 / 644 | 0.19 / 0.23 / 0 / 631 |
| play24same | 1.40 / 1.54 / 1287 / 0 | 0.79 / 0.85 / 17 / 232 | 0.55 / 0.60 / 0 / 342 | 0.48 / 0.53 / 0 / 420 | 0.48 / 0.57 / 0 / 827 |
| play31same | 2.01 / 2.16 / 1019 / 0 | 1.13 / 1.19 / 1781 / 274 | 0.78 / 0.84 / 10 / 341 | 0.66 / 0.72 / 4 / 529 | 0.63 / 0.70 / 4 / 609 |


**Buffer 64, acoustics on** (mean cpuLoad / max / overruns in 8 s / worstWaitUs; wg = workersInWorkgroup)

| scenario | 1 | 2 | 4 | 6 | 8 |
|---|---|---|---|---|---|
| idle | 0.11 / 0.12 / 0 / 0 | 0.11 / 0.12 / 0 / 0 | 0.11 / 0.13 / 0 / 0 | 0.12 / 0.12 / 0 / 0 | 0.11 / 0.12 / 0 / 0 |
| tutti11 | 0.44 / 0.58 / 0 / 0 | 0.32 / 0.35 / 0 / 358 | 0.26 / 0.29 / 0 / 366 | 0.24 / 0.27 / 0 / 376 | 0.28 / 0.36 / 0 / 580 |
| tutti11same | 0.43 / 0.51 / 8 / 0 | 0.32 / 0.38 / 3 / 316 | 0.27 / 0.30 / 0 / 381 | 0.23 / 0.26 / 0 / 351 | 0.24 / 0.34 / 0 / 580 |
| play16 | 0.82 / 0.89 / 436 / 0 | 0.65 / 0.70 / 21 / 516 | 0.48 / 0.52 / 0 / 378 | 0.43 / 0.47 / 0 / 476 | 0.46 / 0.53 / 0 / 663 |
| play24same | 1.80 / 1.97 / 2175 / 0 | 1.25 / 1.40 / 3028 / 172 | 0.86 / 0.98 / 490 / 326 | 0.82 / 0.87 / 202 / 486 | 0.83 / 0.93 / 329 / 724 |
| play31same | 2.70 / 2.90 / 1640 / 0 | 1.79 / 1.93 / 2187 / 158 | 1.26 / 1.35 / 2811 / 276 | 1.16 / 1.41 / 3297 / 704 | 1.13 / 1.28 / 3244 / 846 |


**Buffer 64, acoustics off** (mean cpuLoad / max / overruns in 8 s / worstWaitUs; wg = workersInWorkgroup)

| scenario | 1 | 2 | 4 | 6 | 8 |
|---|---|---|---|---|---|
| idle | 0.01 / 0.01 / 0 / 0 | 0.01 / 0.01 / 0 / 0 | 0.01 / 0.01 / 0 / 0 | 0.01 / 0.01 / 0 / 0 | 0.01 / 0.01 / 0 / 0 |
| tutti11 | 0.33 / 0.36 / 0 / 0 | 0.23 / 0.40 / 2 / 6906 | 0.15 / 0.17 / 0 / 367 | 0.14 / 0.16 / 0 / 524 | 0.14 / 0.23 / 0 / 463 |
| tutti11same | 0.35 / 0.43 / 5 / 0 | 0.23 / 0.28 / 3 / 196 | 0.15 / 0.18 / 0 / 769 | 0.13 / 0.14 / 0 / 423 | 0.14 / 0.24 / 0 / 645 |
| play16 | 0.79 / 0.85 / 293 / 0 | 0.54 / 0.60 / 1 / 428 | 0.37 / 0.40 / 0 / 409 | 0.31 / 0.35 / 0 / 589 | 0.32 / 0.38 / 0 / 652 |
| play24same | 1.90 / 2.01 / 2093 / 0 | 1.13 / 1.25 / 2684 / 146 | 0.78 / 0.83 / 47 / 308 | 0.67 / 0.74 / 19 / 607 | 0.68 / 0.76 / 16 / 660 |
| play31same | 2.71 / 2.96 / 1639 / 0 | 1.63 / 1.74 / 2307 / 203 | 1.14 / 1.23 / 3400 / 379 | 1.01 / 1.11 / 2502 / 471 | 0.98 / 1.06 / 2110 / 762 |


The acoustics share (`acoustics.cpuLoad`) stayed at 0.10–0.12 for every thread count (it runs serially on the audio thread).
Single outliers of worstWaitUs (23 410 us at b128/on/t8/play16, 10 167 at b128/on/t4/play24same, 6 906 at b64/off/t2/tutti11)
are single late jobs; the 8 s means around them are normal.

### A/B on the same evening: PR #34 build vs the PR #33 build

Same test engine, buffer 64, acoustics on, two runs each (cpuLoad mean / overruns in 8 s):

| scenario, threads | PR #33 build (29f1c67) | PR #34 build (b226cbf) |
|---|---|---|
| play16, 1 | 0.80/337, 0.92/1745 | 0.81/388, 0.91/1460 |
| play16, 6 | 0.35/0, 0.36/0 | 0.39/0, 0.39/0 |
| play16, 8 | 0.36/0, 0.38/0 | 0.40/0, 0.38/0 |
| play24same, 1 | 1.79/2207, 1.93/2069 | 1.77/2213, 1.94/2084 |
| play24same, 6 | **0.64/10, 0.64/4** | **0.76/47, 0.77/50** |
| play24same, 8 | 0.68/129, 0.69/144 | 0.77/143, 0.77/101 |

Serial (1 thread) is identical. With 6 threads PR #34 is about 10–20 % worse and has more overruns. Both builds join the
workgroup (both report 7 workers). The difference in code: PR #33 gives its workers the Mach real-time
(time-constraint) policy for the buffer period; PR #34 starts plain `std::thread`s and only joins the workgroup, so its
workers keep the default scheduling priority. Likely cause, not proven by a separate run. Suggest porting the real-time
policy from PR #33 into PR #34 (or keeping PR #33's RenderPool part).

## 4. Plugin multi-threading settings (report only, nothing changed)

- **Kontakt 8:** global preference, not per instance. `~/Library/Preferences/com.native-instruments.Kontakt 8.plist`:
  `numCPUs_VST = 12` (plugin), `numCPUs = 12` (standalone), i.e. Multiprocessor support **on, 12 cores**. Unchanged since
  the 2026-12-09 backup. The Kontakt instance states (`SM_*.state.json`) are binary NI chunks; no thread setting found in them.
  An earlier `sample` (b64, 6 threads, play24same) shows 264 `AuxProcess` threads (11 per Kontakt instance) running
  `NI::DSP::Convolver_FFTW` and the audio thread waiting on them (`semaphore_wait` inside `Convolver_FFTW::processBuffer`).
  These threads are not in our workgroup. Turning it off (Options › Engine › Multiprocessor support = Off) is the usual
  rule for hosts that render in parallel, but it is the Owner's global setting (also used by Cubase/VEP): A/B only with his yes.
- **UVI Workstation (IRCAM parts and the woodwind/brass leaders):** no multi-core / thread setting exists in its preferences
  (`com.uvisoundsource.UVIWorkstation*.plist`, `UVIWorkstation.settings`) or in the instance state (decoded `<UVI4><Engine …>`
  XML: no thread attribute). The earlier `sample` shows no UVI worker pool, only `ConvolutionWorkerThread`s (convolver insert).
  Nothing to switch off as far as the files show.

## 5. Recommendation (proposal, default not changed in code)

**Default `threads = 6`** at buffer 128 (and 64):
- b128, acoustics on: play24same 1.30 → 0.56 with **0 overruns** (1423 at 1 thread); tutti11 0.36 → 0.22.
- 8 threads give nothing more (0.56, 3 overruns) and have a higher worstWaitUs; with 7 workers + the audio thread all 8
  performance cores are taken, together with Kontakt's own aux threads.
- 4 threads already remove most overruns at b128 but leave 23 (play24same) and 106 (play31same).
- Buffer 64 stays unsafe for big tutti on this build (play24same 202 overruns at 6 threads); b128 remains the default buffer.
- Before setting the default: give the workers the real-time policy (section 3 A/B) and re-run this sweep.
