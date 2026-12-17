# Status (delta-engine, default branch claude/project-thread-21t01u), updated 2026-12-05 (horn)

Textures rule in the engine (2026-12-15, branch `claude/project-thread-hehhw6`): per-part output stage in the performer (level offset via trim, output pair, width, plugin parameters, dynamics range), `instrument.output.set`, texture performers `frozen_strings`, `intimate_strings`, `liikkuva_hi`, `liikkuva_lo` (docs/PERFORMER.md, "Output stage"). Built and run on the Mac: see the PR for the result.
Multi-core render, stage B (2026-12-15, branch `claude/project-thread-euwt4f`; needs delta-acoustics PR #15, live 1.8.0): with more than one render thread the reverb's per-source work (Direct, Early, late send) runs on the render pool via `AcousticsSink::parallelBegin / parallelRender / parallelFinish` (`dacoust_live_begin / render_sources / finish`); the shared late field and the mic mix stay serial in finish. One thread or a sink without the pass: the old `process()` call. Tests in `tests/AcousticsTests.cpp` (same sound as one thread within 1e-5 of peak, no allocation on any thread); Linux only, Mac measurements pending.

Prerender support (2026-12-13, branch `claude/project-thread-ug4hjz`, stage 1 of delta-workstation `docs/specs/DELTA_WORKSTATION_PRERENDER_SPEC_20261213.md`): a background capture slot beside the user's (`capture.start background:true`, `capture.stop|status background:true`, `engine.status.backgroundCapturing`), summed capture sources (`sums:[{name,tokens}]`), sampler `noteOn offset` (start inside the sound, 7 ms fade-in) and `noteOff fade_us`, instrument `gain` event (sample-accurate output gain ramp) and performer `partGain`, `sound` `offset` / `fade_ms`. Contract: `contracts/engine-protocol-v0.md` ("Events: gain, ...", Capture), schema updated. Tests `tests/PrerenderTests.cpp`; full suite green on Linux (171 cases, no warnings). Not run on the Mac.

Multi-core render, stage 1 (2026-12-08, branch `claude/project-thread-vg94hs`): `RenderPool` (worker threads, plain, no workgroup yet) renders awake instruments in parallel; the rest of the chunk stays serial, so output is bit-identical to the serial render. `engine.render.threads.set`, `engine.status.render`; default 1 thread. Tests `tests/RenderPoolTests.cpp` (Linux, incl. ThreadSanitizer). Not run on the Mac. Next: stage 2 (audio workgroup join, Mac measurements). See `docs/MULTICORE_RENDER.md`.

Sampler (2026-12-08, branch `claude/project-thread-tjccf6`, not built yet when written; Mac build pending): built-in instrument `delta.sampler`
(frozen sounds as one-shots; gain, tape-style tuning, reverse, start/end, fades), commands `sampler.sound.load|set|remove|list`, performer part
`kind:"sampler"` + `sound` event (the audio layer: same leader, same acoustics source). See `docs/SAMPLER.md`; tests `tests/SamplerTests.cpp`.

Capacity (2026-12-08, branch `claude/project-thread-hx8kac`): instrument slots 64 -> 1024, acoustics sources 64 -> 1024, slot id 16-bit, audio loops walk only the occupied slot range. See `docs/LIMITS.md`; tests `tests/CapacityTests.cpp`. Not yet run on the Mac.

Plugin sleep (2026-12-08, branch `claude/plugin-sleep`): silent instruments (no held notes, no MIDI, output <= -90 dBFS for 1 s) are not rendered; the first event wakes them in the same block; performer parts keep controllers and replay them on wake, other instruments are woken by controllers. `engine.sleep.set`, `engine.status.sleep`. M1 at buffer 64: idle 0.45-0.54 -> 0.12-0.13, 11-leader tutti 0.79-0.85 -> 0.41-0.43 with 0 overruns. See `docs/PLUGIN_SLEEP.md`; tests `tests/SleepTests.cpp`.

NaN / inf guard (2026-12-08, Owner request, branch `claude/project-thread-865gti`, needs delta-acoustics PR 5 for the reverb's own state reset):
- Master: sanitizer always on (limiter on or off), NaN / inf / beyond +-1e6 replaced by 0 before gain and meters; branch-free detection, fix pass only on a bad block. Counter `nonFiniteCount` in `master.meter`.
- Every instrument: output checked after each block; a bad block is silenced (that part only) and counted. Acoustics sink output checked per piece; a bad piece is silenced and counted.
- `engine.status` counters: `nonFiniteInstrumentBlocks`, `nonFiniteAcousticsBlocks`, `nonFiniteMasterSamples`. Tests `tests/NanGuardTests.cpp`. Not yet built or run (Linux has no JUCE deps; Mac build pending).

Woodwind performers merged into the default branch (it acts as main), Owner's decision 2026-12-04:
- Flute (PR 3): `performer.*` commands (technique routing across resident parts) + flute performer; timbre matching stages in `docs/TIMBRE_MATCH.md`.
- Oboe (PR 6): `performers/oboe_1.performer.json`, `docs/OBOE_HANDOFF.md`.
- Clarinet (PR 4): `performers/clarinet_1.performer.json`, `docs/CLARINET_HANDOFF.md`.
- Bassoon (PR 5): `performers/bassoon_1.performer.json`, `docs/BASSOON_HANDOFF.md` (IRCAM keyswitches moved to 12..22 with `scripts/ircam_ks_transpose.py`).
- Each stage was accepted by the Owner after listening. Engine states (`delta-engine-m0/run/<instrument>/state`) stay outside the repo.
- Build on macOS with `-DDELTA_ACOUSTICS_DIR=<delta-acoustics>`: no warnings, all tests pass (150 test cases, 2026-12-04).
- Known issue: a build without acoustics (`DELTA_WITH_ACOUSTICS=OFF`) fails in `src/core/Acoustics.cpp` (calls `dacoust_stage_to_rel` / `dacoust_stage_from_rel` outside the acoustics guard; from PR 2).
- Violin (branch `claude/violin-performer-wt`, draft PR 9, Owner: "sounds coherent"; Timbral Shaping bars set 2026-12-05): `performers/violin_1.performer.json` = Samplemodeling Violin Solo (Kontakt) + 21 IRCAM presets, `docs/VIOLIN_HANDOFF.md`. Engine: performers take up to 32 parts and a keyswitch `select.before` (reset keyswitch for latching scripts).
- Viola (branch `claude/viola-performer-wt`; merged on the Owner's word without a listening, 2026-12-05): `performers/viola_1.performer.json` = Samplemodeling Viola Solo (Kontakt, body Vla S 5) + 23 IRCAM presets, `docs/VIOLA_HANDOFF.md`. Timbral Shaping not done yet.
- Cello (branch `claude/cello-performer-wt`; merged on the Owner's word without a listening, 2026-12-05): `performers/cello_1.performer.json` = Samplemodeling Cello Solo (Kontakt, body Vc S 1) + 21 IRCAM presets, `docs/CELLO_HANDOFF.md`. Timbral Shaping not done yet.
- Double bass (branch `claude/contrabass-performer-wt`; merged on the Owner's word without a listening, 2026-12-05): `performers/contrabass_1.performer.json` = Samplemodeling Double Bass Solo (Kontakt, body Db S 6, script transpose +12 st so keys = sounding pitch) + 22 IRCAM presets (menu / transition keyswitches moved -12), `docs/CONTRABASS_HANDOFF.md`. Timbral Shaping not done yet.
- Horn (branch `claude/horn-performer-wt`, draft PR, waiting for the Owner's listening): `performers/horn_1.performer.json` = Acoustic Samples VBrass French Horn 1 (`V_Hn_1`) + IRCAM Classical / Extended / Transitions (Extended and Transitions keyswitches moved -12), `docs/HORN_HANDOFF.md`. Shared brass / saxophone scripts `scripts/brass_*.py` (table `scripts/brass_ks.py`) for the alto saxophone, trumpet and trombone stages that follow.
- Open: engine EQ module, per-pitch gain, separate IRCAM instances per part, fixed durations.

- Prerender stage 2 (branch `claude/project-thread-gtxb7x`): `engine.cost` (position, buffer, threads, smoothed render cost per instrument; the cost is now kept for every thread count and is 0 while an instrument sleeps; `renderCostNs` is atomic). Test in `tests/RenderPoolTests.cpp`. Not built or run yet in the cloud container (no JUCE build there); to be built and run on the Mac.
