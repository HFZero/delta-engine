# DELTA engine vs. the Owner's VEP + Cubase template (2026-12-12)

Measured on the Owner's Mac Studio (12 cores, 48 kHz, Audient EVO16) on 2026-12-12, 22:00-23:35, with the
Owner's go-ahead. The DELTA engine and live M1 were stopped for the whole run.

## Setup

- Cubase 15, project "Untitled1" created from the template "DELTA TEST Serial" (same as VEP_Marzec). Not saved.
- VEP Server 8.1.933, project "Template_marzec_network" (instances "AS | IR2", "SA | VSL"; PERC on the second PC, which was off).
  VEP engine uses 6 of 12 threads (its status bar "6 / 12"). Not saved.
- Divisimate 2 running; its virtual ports loop back (a message written to "Divisimate Port NN" arrives on the input of the same name),
  so the Divisimate matrix was not touched.
- MIDI path: `tools/vep-compare/send_divisimate.py` plays the scenario SMF (`gen_midi.py` output, same events as the engine runs)
  into the Divisimate ports with the port/channel each template track listens on (from `orchestra_map_DELTA_TEST_Serial.tsv`).
  Cubase forwards it to VEP only for record-enabled tracks. The template has the preference "Enable Record on Selected MIDI Track"
  on, so the 24 tracks were made live by selecting them together (Cmd-click). Afterwards only V_Fl_1 was selected again (original state).
- Buffer changed in Cubase Studio Setup > Audient EVO16 > Control Panel (VEP follows the host buffer). Order 512, 256, 128; ends at 128 (original).
- Metrics: `measure_external.py` (CPU % of one core per process, 1 s samples, `ps`), VEP's own per-instance load meter
  (read off the screen), Cubase Audio Performance Monitor dropout counters (Real Time / ASIO-Guard).
- Not measured: audio clicks (no realtime recording path was set up; Cubase "Audio Outputs: Not Connected", Control Room connected),
  so `clicks.py` was not run.

## Template routing facts that matter

- SecA and SecB of each section feed the same VEP instrument (same VEP input/channel).
- All three SecC tracks (Vln1/Vln2/Vla) listen on Divisimate Port 17 ch 4, so one stream (SM_Ch_C_Vln1) is sent there and drives
  all three SecC instruments (on "SA | VSL"); the Vln2/Vla SecC streams are dropped.
- So 22 token streams reach about 21 distinct VEP instruments; the engine runs 24.
- The whole template is loaded in VEP (hundreds of instruments), not only the 24. This is the realistic case for the Owner.

## Results

### Idle (no notes)

| Buffer | VEP meter AS / SA | VEP process CPU | Cubase process CPU | Sum (cores) |
|---|---|---|---|---|
| 128 | 91-106 % / 83-101 % | 390-420 % | 360-370 % | ~7.9 |
| 256 | 60 % / 59 % | 293 % | 286 % | ~5.8 |
| 512 | 42-45 % / 36-37 % | 200 % | 255 % | ~4.6 |

DELTA engine at 128 with 83 instruments loaded, idle: cpuLoad 0.10-0.27, about 0.24 core (idle instruments sleep).

### Playing (24 tracks, mean over the scenario; VEP + Cubase process CPU in % of one core)

| Buffer | C0 (no CC) | R (realistic CC, ~6200 ev/s) | C2 (upper bound) | VEP meter during R | Cubase dropouts |
|---|---|---|---|---|---|
| 512 | 626-681 % | 657-711 % | 665-684 % | not read | 0 |
| 256 | 768-870 % | 781-855 % | 744-794 % | AS | IR2 89-118 % (ramp10), 92-99 % | 0 |
| 128 | 862 % (play24same) | 786 % (ramp10, split10) | - | AS | IR2 93 % right after | 0 |

Per cell: `docs/vep-compare-data/summary.txt` (VEP and Cubase separately, mean and max), raw CSVs in `docs/vep-compare-data/b*/`.

DELTA engine (multicore stage 2, 6 threads, R profile), `docs/MULTICORE_RENDER.md` on `claude/project-thread-sqq9hy`:

| Buffer | cpuLoad | Overruns per 24 s |
|---|---|---|
| 128 | 0.58-0.67 | 18-300 |
| 256 | 0.48-0.54 | 0-4 |
| 512 | 0.40-0.46 | 0 |

## Reading

- At 128 the template is already overloaded before any note: VEP's own meter shows the AS | IR2 instance at 91-106 %. Playing cannot
  be judged there; the process CPU even drops in some cells (the host misses deadlines instead of doing more work).
- At 256 VEP's meter goes over 100 % (up to 118 %) in the fast passages with realistic CC: expect audible dropouts from VEP. Our engine at 256:
  0-4 overruns per 24 s.
- At 512 VEP + Cubase use 6.3-7.1 cores while playing, 4.6 cores idle. Our engine at 512: cpuLoad 0.40-0.46, no overruns.
- Most of the external cost is idle cost: instruments that are loaded but silent still run (Kontakt/UVI/Synchron in VEP, plus Cubase's
  ~1100 tracks). The playing increment at 512 is about 2-2.5 cores for 24 instruments.
- Cubase's dropout counter stayed at 0 % everywhere: VEP is connected through the VEP plugin with its own latency buffers, so VEP-side
  overloads are not visible to Cubase. VEP's own meter is the relevant indicator.
- C2 is not higher than R in process CPU: `send_divisimate.py` (Python, one thread) could not keep up with C2's ~20000 events/s under load
  (send lateness p99 up to 68 ms at 256), so C2 is not a valid upper bound in this setup.

## Caveats

- Not the same instrument set: the template has the whole orchestra loaded (only 24 play); the engine had 24 (or 83 idle) loaded.
  This is the realistic comparison for working with the template, not an instrument-for-instrument benchmark.
- Process CPU % (sum over threads) and the engine's cpuLoad (callback time / buffer period) are different measures.
  VEP's meter is the closest analogue to cpuLoad.
- No click count from audio (no recording path). Dropouts of VEP are inferred from its meter > 100 %.
- The MIDI sender adds lateness under load (median 0.3-2.9 ms, p99 up to 68 ms at 256 / 78 ms at 128); this affects timing, not load.
- One run per cell.
- SM section libraries: per mapping.tsv, the section/solo SM instruments are assumed to be the same as the engine's; SecA/SecB share one instrument.

## State left behind

- Cubase: buffer 128 (original), project not saved, V_Fl_1 selected (original). BRASS_AS and STRINGS_SM folders were expanded in the track list,
  Audio Performance Monitor window open. Preferences and Track Controls Settings were opened and cancelled without changes.
- VEP: not saved, the V_Winds folder in "AS | IR2" expanded.
- Backup of the templates before the session: `~/Desktop/DELTA-backup-20261212/` (SHA256SUMS.txt).
