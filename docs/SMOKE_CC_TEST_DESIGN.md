# CC smoke test for the multi-core render: design (not run)

Goal: cpuLoad / overruns of the 24-instrument scenarios when every playing instrument also receives all its performance controllers, continuously.
Sources: `scripts/*_cc_map.py`, `docs/HANDOFF.md` (flute CC list), `docs/TIMBRE_MATCH.md`, `docs/TIMBRAL_SHAPING.md`, `docs/PLUGIN_SLEEP.md`, `docs/PERFORMER.md`, `contracts/engine-protocol-v0.md`, `src/core/Engine.{h,cpp}`.
Not in this repo (must be read on the Mac before the run): definitions of `run16` / `run32` / `runchord` (no branch of delta-engine mentions them; `docs/MULTICORE_RENDER.md` has only idle / tutti11 / play16 / play24same / play31same), the play24same token list (`~/DELTA-Agent-Lab/multicore-test/play.py`), brass / sax CC tables (`delta-m1/HORN_CONTROLS.md`, `horn_cc_map.py`; brass performers are on unmerged branches).

## 1. Controllers per instrument kind

Classes: **E** expression (fast), **A** articulation / tone production (medium), **T** timbre / drift (slow). PB = pitch bend (E, optional row).

| kind (plugin) | modulate | skip (reason) |
|---|---|---|
| Flute `V_Fl_1` (AS model, UVI) | E: CC11 wind, CC1 vibrato amount, PB. A: CC15 flutter, CC16 half-valve, CC17 attack sharpness, CC20 air, CC21 natural air, CC22 extra air, CC23 chiffs, CC24 tongue, CC28/29/30 vibrato pitch / volume / timbre depth, CC31 vibrato speed, CC14 vibrato variation. T: CC25 max detune, CC26 tune-in attack, CC27 release pitch drift, CC88-90 EQ low / mid / high (composer timbre scheme) | CC109-111 mics, CC18 close-mics volume (mix / space, same class as ER); CC91, CC93, CC102-108 (owned by the script / preset); CC7, CC10; program change |
| Oboe `V_Ob_1` | as flute, without CC22; CC23 = key noises | as flute (script has no extra air / chiffs) |
| Clarinet `V_Cl_1`, Bassoon `V_Bn_1` | as oboe (auto vibrato is on in the preset: CC1 adds to it) | as flute, plus CC113 virtual-space mics (kept 0), CC112 free |
| Horn `V_Hn_1`, Trombone `V_Tbn_1`, Alto sax `V_ASax_1` (AS VHorns / VBrass, UVI) | E: CC11 airflow, CC1 vibrato (horn: glide also listens to CC1), PB. A / T: every CC in 14-17, 20-31, 88-90 that the state really maps (list printed by `brass_cc_map.py` as `mapped [...]`); names from `HORN_CONTROLS.md` | CC109-112 mics, CC113, CC18; CC91 / 93 / 102-108; anything in `missing [...]` |
| Solo strings `SM_Vn/Va/Vc/Db_Solo` (Sample Modeling, Kontakt) | E: CC11 dynamics, CC1 vibrato intensity, PB. A: CC19 vibrato rate, CC21 bow noise, CC22 overtones, CC23 vibrato delay, CC24 dynamics-to-pitch, CC26 attack / marcato duration, CC27 release type, CC28 attack detuning, CC33 dynamic modulation, CC5 portamento time. T: **violin CC91** (acts, measured) and **CC90** (formant shift, acts while CC91 != 64) | CC92 / 93 on the violin and CC90-93 on viola / cello / bass: inert as measured 2026-12-08 (< 0.7 dB, bars are zero) -> only after gate (5) passes. CC29 ER, CC31 ER pre-delay, CC14 distance, CC34-36 / 98 reverb, CC100 body IR (= instrument choice), CC38 attack type and CC64 bow-change (technique / mode switches owned by the performer), CC25 initial ramp (setup value 127), CC7, CC10, keyswitches |
| SM sections `SM_En_*`, `SM_Ch_A/B/C_*` (same script) | as solo strings E + A. Ensemble vibrato: vendor list says CC99, the profile sends CC1 -> gate decides which one | as solo; CC90-93 not measured on Ensemble / Chamber -> gate first |
| IRCAM parts `IR_*` (UVI, Modwheel mode) | E: CC1 only (= dynamics and timbre layer; this is the composer's CC11 after translation) | CC11 (part gain, written by the performer as `level_trim_db`), keyswitch notes, expression-mode / FX switches; no vibrato control exists; PB not verified |

## 2. Curves, rates, quantisation

- Value(t) = centre + amp * (0.7 sin(2 pi f1 t + p1) + 0.3 sin(2 pi f2 t + p2)), f2 = 2.7 * f1 (never periodic with the notes). f1 and phases drawn once per (token, CC) from a PRNG seeded with `20261212 + crc32(token:cc)`: reproducible, and no two instruments move in step.
- E: sample grid 5 ms (200 Hz), f1 0.5-3 Hz. CC11 centre 75 amp 35 (never 0: SM does not play without CC11), CC1 centre 50 amp 45, PB 8192 +- 600 at 100 Hz.
- A: grid 20 ms (50 Hz), f1 0.2-1 Hz, amp 30 around the state's own value (clamped 1..127; CC15 flutter 0..90; CC27 crosses 64).
- T: grid 40 ms (25 Hz), f1 0.1-0.5 Hz, amp 25 around the state's value (CC90 / 91 centre 64).
- Round to int 0-127, send only when the integer changed (PB: every grid point).
- Transport: the whole run is generated and serialised before the measurement (one `events.schedule` line per token per 20 ms batch, events carry sample-exact `at` on their grid). Sender writes batches 40-60 ms ahead of `at`, reads replies asynchronously. No `"at":"now"`, no `played` subscription during measurement.
- Main path: `events.schedule` straight to the 24 playing tokens (as `play.py` sends notes). CC90 / 91 need `"source":"timbre"`: performer-synced SM parts drop CC90-93 otherwise (`instrument.cc.drop.set`). Test engine only, never `m1.sock`.
- CC levels: **C0** none (today's baseline), **C1** E only (CC11 + CC1), **C2** everything in the table that passed the gate.

## 3. Run matrix and counters

| axis | values |
|---|---|
| scenario | run16 (16ths, 140 bpm = 9.3 notes/s), run32 (32nds, 120 bpm = 16 notes/s), runchord, play24same; same 24 tokens in all |
| CC level | C0 and C2 everywhere; C1 only on run16 |
| threads | 1 (serial reference, expected overloaded), 6 |
| buffer | 128, 64 (engine restart between buffers) |
| runs | 2 per cell, order C0 / C2 / C0 / C2 inside one session; 16 s window, `engine.status` every 0.25 s, all asleep before each cell |

4 x 2 x 2 x 2 x 2 = 64 cells + 8 (C1) + 4 (run16, C2, 6 threads, both buffers, CCs sent through `performer.events.schedule`, to see the fan-out to every part) = 76 cells, about 30 min.
Report per cell: `cpuLoad` mean / max / p95; `counters.callbackOverruns` delta (also normalised to 8 s for the old tables); `render.worstWaitUs`, `parallelRuns`, `jobsOnWorkers`, `workgroupWorkers`; `acoustics.cpuLoad`; `sleep.sleeping` (must stay = instruments - 24); deltas of `fifoOverflow`, `pendingOverflow`, `lateEvents`, `staleEvents`, `nonFinite*`; `dropped` from `instrument.cc.drop.set`; sender side: events sent, `accepted`, `queue_full`, max `lateBySamples`, worst batch lateness; process CPU (`ps`) of engine and sender. Headline number: C2 minus C0 per cell.

## 4. Event volume (estimate, send-on-change)

Per CC: E about 150-170 /s (capped by the 200 Hz grid), A about 40 /s, T about 15 /s, PB 100 /s.
AS wind / brass model: 2 E + 12-13 A + 6 T + PB = about 1000 /s. SM solo or section: 2 E + 10 A (+ 2 T on the violin) + PB = about 820-850 /s. IRCAM part: about 170 /s.
24 playing (assumed 7 models + 4 SM solo + 10 SM sections + 3 IRCAM; replace with the real list): **about 19 000 CC events/s**, i.e. about 50 per 128-sample block, 2 per instrument per block; near the MIDI 1.0 wire limit (about 1000 messages/s) per instrument, so it is an upper bound of real playing. Notes add at most 24 x 32 = 770 /s. 1200 command lines/s. Pending events at 60 ms lead: about 1150 of 8192.
Through the performers the same CCs fan out to every part (violin_1 22 parts): over 100 000 events/s into the FIFO; that is why it is a separate 4-cell row.

## 5. Gate: prove what each CC controls before any load run (no listening render)

1. Static: UVI states: decode with `scripts/uvi_state.py`, list `SignalConnection Source="@MIDI CC n" Destination=...` under `EventProcessor0` plus `windCC` / `vibratoCC`; a CC without a connection is removed for that token. IRCAM: `ModwheelCC` = 1 and Modwheel mode in the state. SM: vendor table in `scripts/violin_cc_map.py`.
2. Delivery: 2 s burst per token with `played` subscribed: lines received = events sent, `dropped` of the drop list unchanged.
3. Host-parameter readback (Kontakt SM exposes script knobs, e.g. Hrm Shft, Hrm Lvl 1-3, vibrato rate): send CC 20, `instrument.params.get`; send CC 100, read again (or topic `params`, `source:"plugin"`). Try the same on UVI after `instrument.params.list refresh:true`; not known to work there.
4. Numeric probe for what 3 cannot show: `capture.start {tokens:[T], master:false}`, one held note (re-attacked for attack / delay / release CCs) at CC lo / mid / hi with the other CCs fixed and CC11 80; compute RMS, spectral centroid, H2-H10, noise ratio, f0 modulation depth and rate, attack time. Pass = change above 3x the repeat scatter (about 1 dB, 3 % centroid, 10 ms). Numbers only, nobody listens. All kinds in parallel on the scratch engine: a few minutes.
Output `cc_gate.json` (token -> CC -> mapped / param / metric / verdict); the generator sends only `pass`. Already known from the docs: violin CC91 and CC90 pass, CC92 / 93 fail; viola / cello / bass CC90-93 fail; flute CC20 and CC22 showed no measurable change on a normal note; flute CC15 and CC17 pass; IRCAM CC1 spans 12-18 dB.

## 6. Risks

- A plugin ignores a CC and the run measures nothing: the gate; inert CCs are listed in the report, not silently sent.
- `ccDropped` is not in `engine.status`; the only reader is the reply of `instrument.cc.drop.set`, which rewrites the list (re-send the same list). Adding it to `counters` is a contract change (Owner).
- Controllers wake leaders and standalone instruments (`PLUGIN_SLEEP.md`): send only to the 24 playing tokens; `sleeping` proves it.
- Queues: FIFO 8192, pending 8192 (drops only visible in `pendingOverflow`), 1024 events per instrument per block. Lead must stay under about 0.2 s at this rate.
- The sender (JSON parsing on the engine's socket threads, the generator process) uses cores of the same Mac: pre-serialised batches, sender CPU reported, C0 uses the same sender with notes only.
- SM smooths controllers (CC90-93 about 250 ms): fast LFOs are partly flattened inside the plugin; the CPU result is still valid, the sound is not a reference.
- CC91 moves the level by up to 6 dB, flutter / half-valve change the model state: master stays muted, `nonFinite*` and limiter GR watched.
- Controller values stay in the plugin instances: test engine on a state copy, no `instrument.state.save`, `performer.init` plus explicit reset (CC15 0, CC90 / 91 64, A / T back to state values) after every cell.
- 1 thread with 24 playing already overruns (1.4-1.8): events are late there by design; that column is a reference only.
- Run-to-run noise on the shared Mac is about 0.03: differences below that are not a result.

## 7. Additions by the Owner (2026-12-12)

- All performance-relevant controllers on every playing instrument (the Owner's words: "all of them are performance-relevant"); still no early reflections and no instrument or preset choice. The mic / space controllers (CC109-113, CC18) skipped in section 1 are the open question: run them as an extra level **C3** (C2 plus mics CC109-111 and CC18 as slow T-class curves) and report C3 minus C2 separately, so the Owner can decide whether they count.
- New scenarios, same 24 playing tokens, CC level C0 and C2:
  - `ramp`: 24 s. 0-6 s long notes (1.8 s held, retriggered every 2 s), then the density rises smoothly (exponential in the inter-onset interval) from 0.5 notes/s to 16 notes/s per instrument by 18 s (32nds at 120 bpm), holds to 24 s. Reports cpuLoad and overruns per 2 s window so the density at which the first overruns appear is visible.
  - `burst`: abrupt transitions, 3 cycles of 4 s long notes then 4 s of run32 (all instruments switch together), per-window reporting again.
- The first trial (all CCs on a 200 Hz grid, 485 CCs) produced about 73 000 events/s, pendingOverflow +102 855 and a quarter of the CCs lost. Use the class grids of section 2 (E 200 Hz, A 50 Hz, T 25 Hz; about 19 000 events/s) and report `pendingOverflow` per cell; if it is still above 0, lower the rate and say so, because that is a protocol limit, not a CPU result.
