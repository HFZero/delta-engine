# Trombone stage handoff (2026-12-05)

Listening page: artifact L2o8bx4DhXE1keDFr29KUy (https://claude.ai/artifact/L2o8bx4DhXE1keDFr29KUy, private to the Owner). Dry / wet (Elbphilharmonie, Decca, seat `trombones`) x matching EQ 0 / 50 / 100 / 160 %, section markers.
Not yet heard by the Owner.

Branch `claude/trombone-performer-wt` (worktree `~/DELTA-Agent-Lab/delta-engine-trombone`), from the trumpet branch tip (shared brass scripts,
docs/HORN_HANDOFF.md). No engine change.

## Model: Acoustic Samples VHorns Trombone 1, token `V_Tbn_1`

- Preset `Trombone 1` from a copy of the Owner's VEP template `AS_IR2_marzec.vep64` (`scripts/brass_states.py trombone`), as the Owner set it there:
  mic 1 at 100 %, mic 2 at 36 %, reverb 0, auto vibrato on, EQ high +1.3; windCC 11, vibratoCC 1. DELTA CC map `scripts/brass_cc_map.py`
  (22 controls; this script has no CC22 lip buzz, CC23 valve noises (slide instrument) or CC30 vibrato timbre).
- Range: the model sounds from E2 = 40 (34 and 37 silent in the scan); IRCAM goes down to Bb1 = 34 (Ord, sfz, Stac, SlapP, OrdT) and has nothing above
  70 in the scan (73 silent), the model plays 73.
- Profile `profiles/as_trombone_modelled.profile.json`: Ord, Leg, Flz (CC15).

## IRCAM: `IR_Tbn_Cls`, `IR_Tbn_Ext`, `IR_Tbn_Trns`, `IR_Tbn_Chrom`

- `12 Trombone`: `_Trombone Classical KS Wheel`, `_Trombone Extended KS`, `_Trombone Transitions KS`, and `Trombone Chromatic Scale` (a preset of its own,
  no keyswitch: its part plays ChromScale with `select.method: always`). Fx off, expression CC1, Dynamic 1.0.
- Keyswitch conflict check: Classical C-1..F#-1 = 12..18, Extended C-1..D#0 = 12..27, Transitions C-1..G#-1 = 12..20. Nothing sounds below Bb1 = 34 on any
  part (probe at 28 / 31 / 33: silent for Ord, PedTone, SlapP), so the factory keyswitches stay; none moved.
- Tokens in Master Registry v1.9.0: Ord, sfz, Flz, sfp, Stac, Cuivre, PedTone, SlapP, cresc, swell, dim, Gliss (slide glissando, the menu's default entry).
  PROPOSED: Fixed05, Fixed1 (not mapped), SordStraight, SordHarmon, SordWahOpen, SordWahClosed, SordWahClosedToOpen, SordWahOpenToClosed, SordCup (as the
  trumpet), NoMouthpiece, OrdT, OrdToFlz, FlzToOrd, OrdToCuivre, CuivreToOrd, ChromScale. Combined paths with `_Flz`.

## Levels, ranges, matching EQ

- Scan (`scripts/timbre/data/trombone_scan.json`, pitches 34..73 step 3): IRCAM Ord minus model, paired per note: +8.9 / +3.8 / +0.3 dB at CC 50 / 80 / 110
  (as on the woodwinds, IRCAM is the louder one at low dynamics). Base trim -4 dB; louder techniques more: harmon -14, harmon flutter / wah closed /
  NoMouthpiece -11.5, straight and cup -10, wah open / wah closed flutter -9.5, wah open-to-closed -9, Gliss -8, FlzToOrd -7.5, OrdToFlz -6.5.
- Ranges (cells within 30 dB of Ord): Classical 34-70 (Flz from 40); mutes 40-70 (harmon from 37); NoMouthpiece 61-70; PedTone 37-46; SlapP 34-46;
  Gliss and ChromScale 49-70.
- Matching EQ IRCAM -> model (`scripts/timbre/data/trombone_eq.json`, fitted 55 Hz..13 kHz): low shelf -6.8 dB @100 Hz, -5.2 @350, -0.8 @1k, +5.2 @3k,
  +1.8 @7k, high shelf +12 @11k (at the limit); residual 6.0 -> 2.8 dB rms over the fitted bands. The model is brighter than IRCAM here (template EQ high +1.3).

## Performer `trombone_1` (5 parts)

- `performers/trombone_1.performer.json`, profiles `profiles/as_trombone_modelled.profile.json`, `profiles/ircam_solo2_trombone_{cls,ext,trns,chrom}.profile.json`.
- Probe (`PROBE_NOTE=53 scripts/performer_probe.py`, 32 techniques; `delta-engine-m0/run/trombone/probe.txt`): every technique routes exactly to its part,
  0 dropped frames (NoMouthpiece, PedTone and SlapP silent at 53, as their ranges say).

## Demo

`scripts/demo/setup_brass.sh trombone`, `trombone_improv.py` (145 s, 84 notes, 32 techniques; the model's low notes are E2, pedal tones and slaps
below it on IRCAM), `brass_mix_variants.py trombone`. Files: `delta-engine-m0/run/trombone/demo/{dry,wet}_{orig,soft,current,strong}.mp3` (not committed).
Rendered on the Mac 2026-12-05 (model and IRCAM passes): 0 warnings, 0 fallbacks, 0 dropped frames. Section levels of the dry sum: model -24 to -35 dB
(the soft chorale and coda lowest), IRCAM -30 to -32 dB.

## Engine states (not in the repo)

`delta-engine-m0/run/trombone/state`: V_Tbn_1 (mapped; `.orig.json` = template preset), IR_Tbn_*. Scratch engine socket `run/trombone/t.sock`.

## Open

By-ear check of trims (the mutes are cut a lot) and EQ; the model's missing pedal register (below E2: IRCAM only); per-pitch gain; engine EQ module;
separate IRCAM instances per part.
