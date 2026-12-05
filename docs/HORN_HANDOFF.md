# Horn stage handoff (2026-12-05)

Listening page: artifact 17QeLYJjnSNDTPo9pg83L6 (https://claude.ai/artifact/17QeLYJjnSNDTPo9pg83L6) (private to the Owner). Dry / wet (Elbphilharmonie, Decca, seat `horn_1`) x matching EQ 0 / 50 / 100 / 160 %,
section markers. Not yet heard by the Owner.

Branch `claude/horn-performer-wt` (worktree `~/DELTA-Agent-Lab/delta-engine-horn`), from the default branch `claude/project-thread-21t01u`
at 2a4d28e (double bass merged). Same process as the woodwinds (docs/BASSOON_HANDOFF.md); no engine change. The brass and saxophone stages
(horn, alto saxophone, trumpet, trombone) share one set of scripts, driven by the table in `scripts/brass_ks.py`.

## Shared brass / saxophone scripts

- `scripts/brass_ks.py`: per instrument the model token and preset, the IRCAM parts (preset path in the template, technique tokens,
  keyswitch notes read from the layer names, C-1 = 12, C0 = 24, C1 = 36) and the keyswitch move per part.
- `scripts/brass_states.py <instrument> <copy of AS_IR2_marzec.vep64> <UVI state> <out dir>`: IRCAM states from the Owner's VEP template copy
  (Part 0 channel 1, reverb / EQ / maximizer off, expression CC1, Dynamic 1.0, keyswitch move with `scripts/ircam_ks_transpose.py`, factory state
  kept as `*.state.factory.json`); for the saxophone / trumpet / trombone also the model state `V_*.state.orig.json` from the same template.
- `scripts/brass_cc_map.py`: universal Acoustic Samples CC scheme on a model state (delta-m1 HORN_CONTROLS.md table).
- `scripts/brass_profiles.py <instrument>`: profiles + `performers/<name>.performer.json` (level trims from `scripts/timbre/data/<instrument>_scan.json`).
  Trim rule as the woodwinds, but trims only cut: if IRCAM Ord is quieter than the model at CC 80, the global trim is 0.
- `scripts/demo/brass_scan.py` (level / range scan), `brass_eq_match.py` (matching EQ IRCAM -> model, offline), `brass_mix_variants.py`
  (dry / wet x EQ 0 / 50 / 100 / 160 %), `brass_play.py` (improvisation machinery from bassoon_improv.py), `setup_brass.sh <instrument>`
  (scratch engine: states, performer, acoustics).

## Model: Acoustic Samples VBrass French Horn 1, token `V_Hn_1`

- The state already in M1 since 2026-12-03 (preset `French Horn 1`, loaded by the Owner: mic 2 only, close mics 100 %, reverb 0, virtual space
  mics 0, EQ low -2), mapped with delta-m1 `horn_cc_map.py`: CC11 airflow, CC1 vibrato, mics CC109-112, virtual space CC113, EQ CC88-90,
  the rest CC14-18 / 20-31. The same preset sits in the template `AS_IR2_marzec.vep64` (there with EQ low 0).
- Profile `profiles/as_horn_modelled.profile.json`: Ord, Leg, Flz (CC15).

## IRCAM: `IR_Hn_Cls`, `IR_Hn_Ext`, `IR_Hn_Trns`

- `10 French Horn`: `_French Horn Classical KS Wheel`, `_French Horn Extended KS`, `_French Horn Transitions KS` (the Transitions preset ships
  ModwheelCC 10; set to 1 like the others).
- Keyswitches: Classical C-1..G#-1 = 12..20 (factory, below the range). Extended C0..F0 = 24..29 and Transitions C0..G0 = 24..31 reach the
  horn's pedal register (the samples go down to Bb1 = 34 at least, the model lower): moved -12 to 12..17 / 12..19.
- Tokens in Master Registry v1.9.0: Ord, sfz, Stac, Flz, Trill, sfp, Sord, Cuivre, SlapP. PROPOSED: TrillMaj2, Fixed05, Fixed1 (not mapped),
  Stopped (hand-stopped; registry `Mut` is string muting by hand), OrdT, OrdToFlz, FlzToOrd, OrdToCuivre, CuivreToOrd, OpenToStopped,
  StoppedToOpen, ChromScale. Combined paths: `Sord_Flz`, `Stopped_Flz`.
- Flutter: token `Flz` routes to the model (CC15), as on the woodwinds; IRCAM Flatterzunge (Classical) is not reachable by token.

## Levels, ranges, matching EQ

- Scan (`scripts/demo/brass_scan.py`, `scripts/timbre/data/horn_scan.json`, pitches 34..76 step 3): IRCAM Ord minus model, paired per note:
  +1.9 / -3.3 / -5.0 dB at CC 50 / 80 / 110. Unlike the woodwinds, IRCAM is quieter than the model at mf and up, and its dynamic span is much
  narrower (model about 11 dB from CC 50 to 110, IRCAM about 4 dB, at Dynamic 1.0 already). Trims only cut, so the global trim is 0 dB; techniques
  louder than IRCAM Ord get the excess: Sord -6, Stopped -8, Stopped_Flz -5.5, OpenToStopped -5.5, Sord_Flz -3.5, Trill -2.5, FlzToOrd -2.5, sfz -1.5.
  In the demo the IRCAM sections of the dry sum are 4-6 dB quieter than the model sections.
- Ranges (cells within 30 dB of Ord): almost everything 34-76; Flz from 43; Sord_Flz / Stopped / Stopped_Flz / Cuivre / Trill from 37;
  TrillMaj2 only 61-73; ChromScale 37-70.
- Matching EQ IRCAM -> model (`scripts/demo/brass_eq_match.py`, `scripts/timbre/data/horn_eq.json`, fitted 55 Hz..13 kHz): low shelf -12 dB @100 Hz,
  -4.7 @350, +12 @1k, -11.5 @3k, -11.9 @7k, high shelf -12 @11k (four sections at the +-12 limit); residual 10.9 -> 4.2 dB rms over the fitted bands. The model
  (mic 2) is 14-18 dB darker than IRCAM above 2.5 kHz and has 10-25 dB less below 100 Hz: check by ear before trusting the EQ.

## Performer `horn_1` (4 parts)

- `performers/horn_1.performer.json`, profiles `profiles/as_horn_modelled.profile.json`, `profiles/ircam_solo2_horn_{cls,ext,trns}.profile.json`.
- Probe (`PROBE_NOTE=55 scripts/performer_probe.py`, 22 techniques; `delta-engine-m0/run/horn/probe.txt`): every technique routes exactly to
  its part, 0 dropped frames; TrillMaj2 is silent at 55 as its range (61-73) says.

## Demo

`scripts/demo/setup_brass.sh horn`, `horn_improv.py` (148 s, 105 notes, 22 techniques), `brass_mix_variants.py horn` (dry / wet x EQ
0 / 50 / 100 / 160 %). Files: `delta-engine-m0/run/horn/demo/{dry,wet}_{orig,soft,current,strong}.mp3` (not committed). Rendered on the Mac
2026-12-05 (model and IRCAM passes): 0 warnings, 0 fallbacks, 0 dropped frames.

## Engine states (not in the repo)

`delta-engine-m0/run/horn/state`: V_Hn_1 (copy of the M1 state), IR_Hn_* (+ `*.state.factory.json` before the keyswitch move). Scratch engine
socket `run/horn/t.sock` (contrabass worktree build binary = default branch code, started from the shell). VEP copies in `run/horn/vep`.

## Open

By-ear check of trims, EQ and the muted / stopped levels; IRCAM dynamic span is narrower than the model's even at Dynamic 1.0; per-pitch gain;
engine EQ module; separate IRCAM instances per part (shared keyswitch bank, see STATUS).
