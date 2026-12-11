# Status (delta-engine, default branch claude/project-thread-21t01u), updated 2026-12-05 (trombone)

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
- Alto saxophone (branch `claude/asax-performer-wt` from the horn branch, draft PR, waiting for the Owner's listening): `performers/asax_1.performer.json` = Acoustic Samples VHorns Alto Sax (`V_ASax_1`, from the Owner's template) + IRCAM Classical / Extended / FX / Transitions (factory keyswitches), `docs/ASAX_HANDOFF.md`.
- Trumpet (branch `claude/trumpet-performer-wt` from the alto saxophone branch, draft PR, waiting for the Owner's listening): `performers/trumpet_1.performer.json` = Acoustic Samples VHorns Trumpet 1 (`V_Tpt_1`, from the Owner's template) + IRCAM Classical / Extended / Transitions (factory keyswitches), `docs/TRUMPET_HANDOFF.md`. IRCAM is 5-10 dB quieter than the model (trims only cut).
- Trombone (branch `claude/trombone-performer-wt` from the trumpet branch, draft PR, waiting for the Owner's listening): `performers/trombone_1.performer.json` = Acoustic Samples VHorns Trombone 1 (`V_Tbn_1`, from the Owner's template, sounds from E2) + IRCAM Classical / Extended / Transitions / Chromatic Scale (factory keyswitches, nothing sounds below Bb1), `docs/TROMBONE_HANDOFF.md`.
- Brass / saxophone merge order: horn PR 14 -> alto saxophone PR 15 -> trumpet PR 16 -> trombone (each branch is cut from the previous one). Level gap to decide: IRCAM below the model on horn (3 dB) and trumpet (5-10 dB), trims only cut.
- Open: engine EQ module, per-pitch gain, separate IRCAM instances per part, fixed durations.
