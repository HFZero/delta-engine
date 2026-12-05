# Alto saxophone stage handoff (2026-12-05)

Listening page: artifact VvQqbYeAqp39NQg8bQNqpU (https://claude.ai/artifact/VvQqbYeAqp39NQg8bQNqpU, private to the Owner). Dry / wet (Elbphilharmonie,
Decca, the clarinet seat: the hall has no saxophone position) x matching EQ 0 / 50 / 100 / 160 %, section markers. Not yet heard by the Owner.

Branch `claude/asax-performer-wt` (worktree `~/DELTA-Agent-Lab/delta-engine-asax`), from the horn branch tip (`claude/horn-performer-wt`, shared
brass / saxophone scripts, see docs/HORN_HANDOFF.md). No engine change. New: `scripts/demo/brass_scan_all.sh <instrument>` (plans, renders and
analyses the whole scan on the instrument's scratch engine).

## Model: Acoustic Samples VHorns Alto Sax, token `V_ASax_1`

- Preset `Alto Sax` from a copy of the Owner's VEP template `AS_IR2_marzec.vep64` (`scripts/brass_states.py asax`, state `V_ASax_1.state.orig.json`),
  as the Owner set it there: mic 1 at 100 %, mic 2 at 32 %, reverb 0, auto vibrato on, EQ flat; windCC 11, vibratoCC 1 (factory).
- DELTA CC map with `scripts/brass_cc_map.py`: 23 controls; the VHorns script has no `buzzControl` (CC22) and no `vibAmountTimbre` (CC30).
- Profile `profiles/as_asax_modelled.profile.json`: Ord, Leg, Flz (CC15).

## IRCAM: `IR_ASax_Cls`, `IR_ASax_Ext`, `IR_ASax_FX`, `IR_ASax_Trns`

- `09 Saxophone Alto in Eb`: `_Saxophone Alto Classical KS Wheel`, `_Saxophone Alto Extended KS`, `Saxophone Alto FX KS` (harmonics glissando, kiss),
  `_Saxophone Alto Transitions KS`. Fx off, expression CC1, Dynamic 1.0.
- Keyswitches (factory, none moved): Classical C1..F1 = 36..41, Extended C0..F1 = 24..41, FX C0..C#0 = 24..25, Transitions C1..A1 = 36..45; all
  below the alto's lowest note Db3 = 49.
- Tokens in Master Registry v1.9.0: Ord, sfp, Stac, Flz, Trill, DblT, QtrTone, AltF (IRCAM "discolored fingering"), NH (harmonic fingering),
  SlapP, SlapU, Bisbig, PlaySing (unison), KeyC, AeolTone, cresc, swell, dim. PROPOSED: TrillMaj2, SlapExpl, BellDnUp, BellLR, PlaySingM2Up,
  PlaySingGliss, Mphon, Backwards, BlowNoReed, HarmGliss, Kiss, OrdT, OrdToFlz, FlzToOrd, GlissSlow, GlissMed, GlissFast, ChromScale.
- Flutter: token `Flz` routes to the model (CC15); IRCAM Flatterzunge is not reachable by token.

## Levels, ranges, matching EQ

- Scan (`scripts/demo/brass_scan.py`, `scripts/timbre/data/asax_scan.json`, pitches 49..82 step 3): IRCAM Ord minus model, paired per note:
  +3.9 / -1.4 / -0.5 dB at CC 50 / 80 / 110, so the global trim is 0 (trims only cut). Louder techniques get the excess: Bisbig -4, FlzToOrd and
  dim -4.5, GlissMed -4.5, OrdToFlz / Flz / Mphon -3.5, DblT / QtrTone -3. The model's level is uneven per note (A5 = 73 about 8 dB below its
  neighbours at CC 80): per-pitch gain is open. In the demo the IRCAM sections of the dry sum are 3-6 dB quieter than the model sections.
- Ranges (cells within 30 dB of Ord): most 49-82; AltF and PlaySing 49-58; PlaySingM2Up 49-64; SlapU, SlapExpl, PlaySingGliss, BlowNoReed,
  HarmGliss, Kiss 49-70; KeyC and GlissSlow/Med/Fast 61-70; cresc measured from 55 (it starts very quietly, offset in the 0.3..1.3 s window -28 dB).
- Matching EQ IRCAM -> model (`scripts/demo/brass_eq_match.py`, `scripts/timbre/data/asax_eq.json`, fitted 130 Hz..13 kHz): low shelf +4.6 dB @200 Hz,
  +7.5 @350, -1.0 @1k, -9.9 @3k, +2.1 @7k, high shelf +0.8 @11k; residual 5.7 -> 2.6 dB rms over the fitted bands (the best fit so far).

## Performer `asax_1` (5 parts)

- `performers/asax_1.performer.json`, profiles `profiles/as_asax_modelled.profile.json`, `profiles/ircam_solo2_asax_{cls,ext,fx,trns}.profile.json`.
- Probe (`PROBE_NOTE=64 scripts/performer_probe.py`, 37 techniques; `delta-engine-m0/run/asax/probe.txt`): every technique routes exactly to its
  part, 0 dropped frames; AltF and PlaySing are silent at 64 as their range (49-58) says.

## Demo

`scripts/demo/setup_brass.sh asax`, `asax_improv.py` (147 s, 107 notes, 37 techniques), `brass_mix_variants.py asax`. Files:
`delta-engine-m0/run/asax/demo/{dry,wet}_{orig,soft,current,strong}.mp3` (not committed). Rendered on the Mac 2026-12-05 (model and IRCAM passes):
0 warnings, 0 fallbacks, 0 dropped frames.

## Engine states (not in the repo)

`delta-engine-m0/run/asax/state`: V_ASax_1 (mapped; `.orig.json` = template preset), IR_ASax_*. Scratch engine socket `run/asax/t.sock`.

## Open

By-ear check of trims and EQ; per-pitch gain of the model; a saxophone position in the hall presets; engine EQ module; separate IRCAM instances
per part.
