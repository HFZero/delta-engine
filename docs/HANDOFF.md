# Delta Engine: handoff (2026-12-03)

This is a summary for the next thread. Live details are on the Owner's Mac under `~/DELTA-Agent-Lab/delta-m1/`.

## State on the Mac (M1, "our" engine)

- **Engine:** branch `claude/project-thread-21t01u` at e8e6dbb, built in `~/DELTA-Agent-Lab/delta-engine-m0/build-m7`.
  - It is built against delta-acoustics `claude/project-thread-cej03i` at f03da43 (dacoust_live 1.2.0).
  - On 2026-12-03, ctest passed on macOS, including the slow-client test.
- **Start:** `delta-m1/start-m1-engine-m7.sh`. It uses buffer 64 @ 48 kHz on the EVO16 and `--acoustics-dir`.
  - Socket: `delta-engine-m0/run/m1.sock`.
  - Do not touch `engine.sock`; it belongs to another thread.
  - The Owner has given standing permission to restart M1 at any time.
- **Loaded:** `SM_Vc_Solo` (Samplemodeling cello, Kontakt) and `V_Fl_1` (UVI flute).
  - State: `run/state/<token>.state.json`.
  - Init events: `<token>.init.json`.
  - Backups: `run/state/*backup*` and `run/state/pre-m6-*`, `pre-m7-*`.
- **Acoustics:** restored from `acoustics.json` at start.
  - Current settings: Abbey Road Studio 1, Decca, compose mode, balance −6/−3/−2, wet 0.
  - Master: +10 dB, limiter at −0.3 dBFS with zero latency.
  - Saved scenes: `katedra_blumlein`, `katedra_blumlein_chor`, `steel_tank_cello_backwards`, `backup-pre-m6`, `backup-pre-m7`.
- **Live input:** Keystation goes through the delta-midi bridge (allocator v2) to the engine as "now" events.
  - Solo parts have no analysis window. Ensemble parts use a 10 ms window (Owner decision, 2026-12-03).
  - The Breath Controller 5.1 and Keystation CCs go through `ctlfwd` (`delta-m1/ctlfwd-start.sh`): blowing → CC11, biting → CC1, pitch bend passed through.
  - `route.sh cello|flute` selects the target. The XY pad at `:8795` follows the route.
- **Acoustics editor, Live mode:** `http://localhost:8766`.
  - Run as `scene_server.py --engine-socket …/m1.sock --port 8766` from `/Users/work/Documents/VSC/delta-acoustics`.
  - An older server on `:8765` (PID 31059) was left running; it is not ours.
- **Helpers in `delta-m1/`:** `ac` (acoustics), `master`, `cc25.sh`.
- **Reports in `delta-m1/`:** `LATENCY.md`, `TEST_SET.md`, `SM_STRINGS_CONTROLS.md`, `FLUTE_CONTROLS.md`, `HARMONIC_PROFILES.md`.

## CC maps

- **Cello (`SM_Vc_Solo`), kept dry for Delta Acoustics (Owner decision):**
  - Init CCs: CC29=0 (early reflections off), CC34=0 (reverb off), CC14=0, CC10=64, CC31=64, CC25=127; body IR CC100 = "Vc S 6".
  - Full list: `SM_STRINGS_CONTROLS.md`.
  - XY pad: X = timbre (CC90–93), Y = life (CC19/23/24/33).
- **Flute (`V_Fl_1`): 23 script parameters mapped to CC, stored in its state.**
  - Mics 1–3: CC85–87. EQ low/mid/high: CC88–90.
  - Air CC20, naturalAir CC21, extraAir CC22, chiffs CC23, tongue CC24.
  - Max detune CC25, tune-in attack CC26, release pitch drift CC27.
  - Vibrato pitch/volume/timbre CC28–30, speed CC31, variation CC14.
  - Flutter CC15, half-valve CC16, attack sharpness CC17, close mics CC18.
  - The script's own CCs (CC11 wind, CC1 vibrato, CC91, CC93) are unchanged.
  - Generator: `delta-m1/flute_cc_map.py`. The format comes from UVI MIDI Learn (`SignalConnection Source="@MIDI CC n"` under the ScriptProcessor).

## Recent engine work on the branch

- Parameter snapshots; latency probe (`engine.latency`).
- Init events (`instrument.init.*`).
- Acoustics integration (`acoustics.*`, scenes, mics, hall remap, source elevation).
- Master gain, meter and limiter.
- `engine.subscribe` topic `acoustics` with a version counter. Note that `acoustics.status.libVersion` is the library version string.
- Non-blocking client sockets.
- `engine.app.mode.set` and `--regular-app` give the engine a Dock icon, so computer-use can click plugin windows. Computer-use cannot see the background app. This is not yet tried on the Mac.

## Open PRs and branches

- delta-engine: no `main` and no open PR for this branch. PR #1 ("Capture engine output to WAV", another thread) is merged into it.
- delta-midi PR #39 (draft, open): midi-bridge, allocator v2 solo fast path, latency report. Merge only on the Owner's "merge"/"scal". No force-push, squash or rebase.

## Next steps (proposed order)

1. Horn (`V_Hn_1` or `V_Flghn_1`) and piano (`STE_Pno_1`, HALion Sonic; `ARTU_Pno_1` retired 2026-12-08) in the test set, each with a CC map and init events.
2. Workstation recording through Acoustics.
3. An XY component in Delta Remote. This needs the Owner's OK to add it to the closed catalogue.
4. A PC instrument over the network (SWAM strings with real bow pressure).
5. A Performer dictionary built from the CC maps.

## Open questions

- Try `--regular-app` on the Mac and check whether computer-use can then reach Kontakt/UVI windows.
- Is the old `:8765` scene_server still needed? The Owner or the Acoustics thread decides.
- `master.meter` peak is max-since-reset. Should the editor reset it per poll?
- Callback overruns occur during instrument load/restore (1–2 per restart). They are not heard during play, but worth a look.

## Update 2026-12-04: flute performer

`claude/flute-performer`: performers (`docs/PERFORMER.md`), flute_1 = modelled flute + IRCAM Cls/Ext/Trns, resident, one acoustics source.
Live M1 runs the `delta-engine-fallback` build (engine PR 18). `scripts/start-m1-performer.sh` starts it on `run/m1.sock` and loads every `performers/*.performer.json` of the checkout the script lives in (override with `PERFORMERS_DIR`, binary with `ENGINE_BIN`). It follows `delta-m1/start-m1-orchestra.sh`: winds/brass load all parts, strings load the SM leader plus 7 core IRCAM parts (Cls CLB SP ST Trem AH Bartok) to stay within 64 instruments; state files are not copied. Previous state files from 2026-12-04 are in `run/state/pre-performer-20261204/`.
