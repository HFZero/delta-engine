# Plugin sleep

Hosted plugins (UVI Workstation, Kontakt, ...) do not stop computing when they are silent: before this change the
engine called `processBlock` on every instrument in every block, and on the M1 orchestra (64 instruments, buffer 64)
an idle engine spent about 0.53 of the buffer time, three quarters of it in silent plugins
(lab report `~/DELTA-Agent-Lab/cpu-report/REPORT.md`, 2026-12-08). Plugin sleep skips those instruments.

## Rules (audio thread, `Engine::renderChunk`)

- **Falls asleep** after `holdMs` (default 1000 ms) in a row in which the instrument had no held notes, received no MIDI
  or parameter event, and the peak of its main output stayed at or below `thresholdDb` (default -90 dBFS). A release or
  sample tail is therefore always rendered to the end (the hold starts only when the output is below the threshold).
  Held notes = note on seen, note off not yet (per channel and key; CC 120 / 123 end them). A held note keeps the
  instrument awake even when its output is silent (a modelled instrument with CC11 = 0).
- **Asleep**: `processBlock` is not called; the instrument's output buffer is exact silence, so mix groups, acoustics
  routing, capture and the latency probe see silence. The acoustics (reverb) is always rendered.
- **Wakes** in the very block of its first note (on or off), channel-mode controller (120..127) or parameter event; the
  event is delivered at its exact sample offset (no event is lost or delayed; the plugin resumes from the state it had
  when its output was already below -90 dBFS, so there is no click and no fade is needed).
- **Controllers and pitch bend**
  - a **performer part** (mix-group follower, `setMixInto`) is *not* woken by controllers 0..119 or pitch bend: the latest
    value per channel and controller is kept and replayed at offset 0 of the waking block, ahead of the waking event.
    The performer sends composer CCs to every part, so this keeps the many silent IRCAM parts asleep while dynamics move.
  - **any other instrument** (standalone, or a group leader such as the Sample Modeling models) is woken by every
    controller, which reaches it in real time. Reason: Sample Modeling smooths CC11; replaying CC11 at the note made the
    first ~30 ms of the note up to 9 dB louder than without sleep (measured, below). Woken by a controller, the
    instrument sleeps again after the hold time if no note follows.
- No allocation, lock or I/O: per-instrument state is fixed arrays (held-note and controller bitsets); the MIDI buffers
  reserve room for a full replay (`EngineConfig::maxDeferredReplay`). Covered by the zero-allocation test.

## Control and status

- `engine.sleep.set` `{enabled?, thresholdDb?, holdMs?}` (contract: `contracts/engine-protocol-v0.md`). Disabling wakes
  every sleeping instrument (with the replay) from the next block.
- `engine.status.sleep` = `{enabled, thresholdDb, holdMs, sleeping, instruments, sleeps, wakes}`; `sleeping` is the
  number of instruments not rendered in the most recent audio block.

## Measurement (Mac, 2026-12-08)

M2 Max, Audient EVO16, 48 kHz, **buffer 64**, M1 orchestra: 11 performers + 2 pianos = 64 instruments (58 UVI, 4 Kontakt
SM, HALion, Piano V3), acoustics on (12 sources). Same build, sleep switched with `engine.sleep.set`; `cpuLoad` from
`engine.status` sampled every 0.25 s for 16 s; master muted. "Tutti" = the 11 leaders each hold one note (retriggered
every 2 s, onsets 0.13 s apart, `cpu-report/play.py`, sent straight to the leaders, not through the performers); the
52 IRCAM parts and the pianos get no notes. Scripts and raw rows: `~/DELTA-Agent-Lab/cpu-report/sleep/`.

Final build (controllers wake leaders, parts defer them), two rounds:

| case (round 1 / round 2) | sleep off: cpuLoad mean (max) | overruns / 16 s | sleep on: cpuLoad mean (max) | overruns / 16 s | sleeping |
|---|---|---|---|---|---|
| idle | 0.45 / 0.54 (0.53 / 0.76) | 0 / 43 | **0.12 / 0.13** (0.13 / 0.15) | 0 / 0 | 64 of 64 |
| tutti 11 | 0.79 / 0.81 (0.90 / 0.96) | 395 / 519 | **0.42 / 0.41** (0.52 / 0.47) | 0 / 0 | 53 of 64 |

First build (controllers deferred for every instrument) gave the same picture: idle 0.52 → 0.13, tutti 0.85 → 0.43,
overruns 865–947 → 0. Process CPU (ps) idle 52–60 % → 19 %, tutti 92–97 % → 54–56 %.

With sleep on the idle engine is down to the reverb (`acoustics.cpuLoad` ≈ 0.10–0.12) plus engine overhead, as
estimated in the CPU report (0.13). Tutti came out lower than the estimate (0.57) because the leaders' own idle cost
between notes also goes away and the pianos sleep. The remaining tutti cost is the 11 playing leaders plus the reverb.

Caveat: five or six other engines from other lab threads (timbre, oboe, clarinet, bassoon, violin, capture) were
running on the Mac during all measurements (load average 5–6), on other cores; they inflate the numbers somewhat and
the spread between rounds (idle with sleep off 0.45–0.54) comes from them. During one idle window 9 wake-ups and
6 late events appeared that the measurement script did not send (something else sent MIDI to m1.sock).

### Does it sound the same after waking?

Dry capture of one token (`capture.start`), CC11 (or CC1) changed from 127 to 30 while the instrument may sleep, note
1 s later; RMS in 10 ms frames, sleep off vs on, two runs each (`cpu-report/sleep/cc11_test.py`):

| instrument | result |
|---|---|
| IR_Vn_Cls (UVI IRCAM part, CC1, controllers deferred) | bit-identical envelopes, off vs on and run to run (0.0 dB difference) |
| SM_Vn_Solo, controllers deferred (first build) | onset sample identical, but the first ~30 ms 8–9 dB louder with sleep on (CC11 smoothing from 127 down to 30 starts at the note) |
| SM_Vn_Solo, controllers wake it (final build) | within the run-to-run spread of sleep off (sleep-off runs differ by up to 4 dB in the first 20 ms themselves) |
| V_Fl_1 (UVI leader) | the plugin varies run to run by itself; no systematic difference |

Not verified: listening by ear; other plugins (Kontakt libraries other than SM, HALion, Piano V3) after long sleep;
playing through the performers (`performer.*` routing) with sleep on — covered by the unit tests only.

## Tuning

- `thresholdDb`: lower it if a plugin's quiet tail is cut audibly (none observed); raise it if a plugin with a constant
  noise floor never sleeps (`sleeping` in the status shows it; all 64 M1 instruments sleep at -90 dBFS).
- `holdMs`: the time an instrument stays rendered after it became silent. Shorter = earlier savings after a phrase, at
  the cost of more sleep/wake cycles.
