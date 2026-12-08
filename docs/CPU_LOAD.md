# CPU load of the M1 engine with 11 performers (2026-12-08)

Owner's Mac (M2 Max), 48 kHz, Audient EVO16, 11 performers = 64 instruments (58 UVIWorkstation, 4 Kontakt 8, 2 pianos),
DELTA Acoustics on (12 sources). `cpuLoad` = audio callback time / buffer time; the whole render runs on one audio thread.
Each number is the mean over a 12 to 16 s window; "overruns" is the growth of `callbackOverruns` in that window.

| buffer | idle (0 notes) | 11 leaders playing (max) | overruns in 16 s, 11 playing |
|---|---|---|---|
| 64 | 0.50–0.54 | 0.87–0.93 (1.03–1.13) | 1242–2508 (10–20 % of callbacks) |
| 128 | 0.38 | 0.68 (0.74) | 0 |
| 256 | 0.32 | 0.51 (0.56) | 0 |
| 512 | 0.33 | 0.44 (0.53) | 0 |

Idle split at buffer 64: plugins about 0.40 (no plugin sleeps; every instance is processed every block, the 52 IRCAM parts
alone cost about 0.29), acoustics 0.11 (about 0.018 + 0.008 per source, independent of the buffer), pianos 0.05, engine
itself about 0.001. A playing leader adds 0.03 to 0.06. Per 64 samples of audio the idle cost is 0.71 ms at buffer 64,
0.51 ms at 128 and about 0.43 ms at 256/512: the difference is the fixed per-call cost of 64 plugin instances.

Hence the default buffer of `scripts/start-m1-performer.sh` is 128. Next steps measured as estimates: skipping silent
instances (idle 0.53 to about 0.13, tutti about 0.9 to about 0.57 at buffer 64) and rendering performers on worker threads.
