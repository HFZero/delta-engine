# Trumpet stage handoff (2026-12-05)

Listening page: artifact 7L55U7zz8cgVoGmjrx35Xj (https://claude.ai/artifact/7L55U7zz8cgVoGmjrx35Xj, private to the Owner). Dry / wet (Elbphilharmonie, Decca, seat `trumpet`) x matching EQ 0 / 50 / 100 / 160 %, section markers.
Not yet heard by the Owner.

Branch `claude/trumpet-performer-wt` (worktree `~/DELTA-Agent-Lab/delta-engine-trumpet`), from the alto saxophone branch tip (shared brass scripts,
docs/HORN_HANDOFF.md). No engine change.

## Model: Acoustic Samples VHorns Trumpet 1, token `V_Tpt_1`

- Preset `Trumpet 1` from a copy of the Owner's VEP template `AS_IR2_marzec.vep64` (`scripts/brass_states.py trumpet`), as the Owner set it there:
  mics 1-4 at 12 / 47 / 29 / 100 %, reverb 0, auto vibrato on, EQ flat; windCC 11, vibratoCC 1. DELTA CC map `scripts/brass_cc_map.py` (23 controls;
  no CC22 lip buzz, no CC30 vibrato timbre on the VHorns script). Profile `profiles/as_trumpet_modelled.profile.json`: Ord, Leg, Flz (CC15).

## IRCAM: `IR_Tpt_Cls`, `IR_Tpt_Ext`, `IR_Tpt_Trns`

- `11 Trumpet in C`: `_Trumpet Classical KS Wheel`, `_Trumpet Extended KS`, `_Trumpet Transitions KS`. Fx off, expression CC1, Dynamic 1.0.
- Keyswitches (factory, none moved): Classical C1..G#1 = 36..44, Extended C0..D#1 = 24..39, Transitions C1..A#1 = 36..46. The IRCAM samples start at
  G3 = 55 (pedal tones: 48-52 sound, 44 does not), so nothing collides.
- Tokens in Master Registry v1.9.0: Ord, sfz, Stac, Flz, Trill, sfp, Cuivre, PedTone, SlapP, cresc, swell, dim. PROPOSED: TrillMaj2, Fixed05, Fixed1
  (not mapped), SordStraight, SordHarmon, SordWahOpen, SordWahClosed, SordWahClosedToOpen, SordWahOpenToClosed, SordCup (mute types: registry `Sord`
  names the mute but not its kind), VocalHarm, IncrIntervals, OrdT, OrdToFlz, FlzToOrd, OrdToCuivre, CuivreToOrd, GlissHalfValve, GlissEmb, GlissHarm.
  Combined paths with `_Flz`.

## Levels, ranges, matching EQ

- Scan (`scripts/timbre/data/trumpet_scan.json`, pitches 52..85 step 3): IRCAM Ord minus model, paired per note: -6.5 / -4.6 / -9.5 dB at CC 50 / 80 / 110.
  IRCAM is clearly quieter than the model and its forte does not grow as much; trims only cut, so the global trim is 0 and only the mutes and gestures
  louder than IRCAM Ord are cut: wah-wah -10 to -11.5, cup -9, VocalHarm -9.5, GlissHalfValve -7, harmon -6.5, straight -5.5, IncrIntervals -6.5,
  FlzToOrd -6, GlissHarm -6.
- Ranges (cells within 30 dB of Ord): Classical / mutes 55-85 (fluttertongue variants to 82); TrillMaj2 55-73; SlapP, VocalHarm, IncrIntervals,
  GlissEmb, GlissHarm 55-70; FlzToOrd 58-79; OrdToCuivre 61-76; GlissHalfValve 55-79; PedTone below the scan (48-52).
- Matching EQ IRCAM -> model (`scripts/timbre/data/trumpet_eq.json`, fitted 165 Hz..13 kHz): low shelf +2.0 dB @250 Hz, -2.8 @350, +2.4 @1k, +0.1 @3k,
  -10.6 @7k, high shelf +12 @11k (at the limit: the IRCAM samples roll off above 10 kHz); residual 4.7 -> 2.9 dB rms over the fitted bands.

## Performer `trumpet_1` (4 parts)

- `performers/trumpet_1.performer.json`, profiles `profiles/as_trumpet_modelled.profile.json`, `profiles/ircam_solo2_trumpet_{cls,ext,trns}.profile.json`.
- Probe (`PROBE_NOTE=67 scripts/performer_probe.py`, 35 techniques; `delta-engine-m0/run/trumpet/probe.txt`): every technique routes exactly to its
  part, 0 dropped frames (PedTone silent at 67, as its range says).

## Demo

`scripts/demo/setup_brass.sh trumpet`, `trumpet_improv.py` (139 s, 96 notes, 35 techniques), `brass_mix_variants.py trumpet`. Files:
`delta-engine-m0/run/trumpet/demo/{dry,wet}_{orig,soft,current,strong}.mp3` (not committed). Rendered on the Mac 2026-12-05 (model and IRCAM passes):
0 warnings, 0 fallbacks, 0 dropped frames. Section levels of the dry sum: model sections -19 to -24 dB, IRCAM sections -27 to -30 dB.

## Engine states (not in the repo)

`delta-engine-m0/run/trumpet/state`: V_Tpt_1 (mapped; `.orig.json` = template preset), IR_Tpt_*. Scratch engine socket `run/trumpet/t.sock`.

## Open

By-ear check of the level gap (IRCAM 5-10 dB below the model at mf-ff: a model trim or a positive IRCAM trim would need an engine change), the mute
trims and the high shelf; per-pitch gain; engine EQ module; separate IRCAM instances per part.
