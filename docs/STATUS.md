# Status (delta-engine, default branch claude/project-thread-21t01u), updated 2026-12-05 (alto saxophone)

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
- Open: engine EQ module, per-pitch gain, separate IRCAM instances per part, fixed durations.
