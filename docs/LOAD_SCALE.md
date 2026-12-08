# Load measurement: performers at buffer 64 (2026-12-04)

Owner's Mac (12 cores, 96 GB), engine M1 (branch `claude/flute-performer` build), buffer 64 @ 48 kHz on the Audient EVO16,
DELTA Acoustics live (classic_hall, blumlein, compose). Script: `scripts/load_scale.py`. Nothing else heavy was running.

Method. A "performer" here is one instrument that is its own acoustics source. The live engine already held cello (`SM_Vc_Solo`,
Kontakt), flute (`V_Fl_1`, UVI), horn (`V_Hn_1`, UVI) and the HALion/Steinway piano (`STE_Pno_1`) as acoustics sources. Each step added
one more copy of each of the four (state file copied under a new token, restored, placed as a new acoustics source on a stage position).
Every instrument plays a three-note chord, re-triggered every 2 s, onsets staggered by 0.13 s between instruments. After 6 s of
warm-up the engine status is polled for 16 s: `cpuLoad` is audio callback time / buffer time (the whole render is one audio thread),
`callbackOverruns` is the growth of the engine's overrun counter in that window (a callback that took longer than the 1.33 ms buffer
= a possible dropout). Master gain was set to -inf during the run and restored (12 dB). Added instruments were unloaded afterwards.

| performers playing (= acoustics sources) | CPU mean | CPU max | acoustics share | overruns in 16 s | RAM (phys_footprint) |
|---|---|---|---|---|---|
| 4 (existing) | 22 % | 25 % | 4 % | 0 | 3.8 GB |
| 8 | 32 % | 36 % | 5 % | 0 | 3.8 GB |
| 12 | 47 % | 52 % | 7 % | 2 | 4.2 GB |
| 16 | 65 % | 70 % | 9 % | **60** | 4.7 GB |

(RAM includes the 8 instruments of the baseline, among them the three IRCAM parts of the flute performer, 1.29 GB for the whole flute
performer. Each added set of four copies cost about 0.4 to 0.5 GB with these instruments; samples that were never played are not
fully resident.)

Findings.
- Idle cost: with 8 instruments loaded and nothing playing the audio thread already uses about 12 %; one playing instrument adds 0 to 4 %.
- **Limit at buffer 64: about 12 performers play without audible risk (47 % CPU, 2 overruns in 16 s, which is the edge); 16 is over it
  (65 % CPU, 60 overruns).** Plan for 10 to 12 simultaneous performers on this audio thread, or raise the buffer (128 doubles the budget per callback).
- Chords starting on the same sample in all instruments are worse than staggered ones: with the four existing instruments and all onsets on one
  sample the first run showed about 9 overruns per 16 s at only 22 % mean CPU (first measurement, not staggered). Onset spikes, not mean load, set the real limit.
- Acoustics itself scales mildly (4 % to 9 % for 4 to 16 sources); the instruments dominate. All engine slots are not reachable at buffer 64 on one thread (the table is now 1024, see LIMITS.md).
- The engine renders every instrument serially on one audio thread. Moving instruments to worker threads would be the way past about 12.

Raw rows: the printed JSON lines of the final run are the table above; the first two runs (not staggered, 4 and 12 instruments) gave
22 %/0.5 and 48 %/21 overruns.
