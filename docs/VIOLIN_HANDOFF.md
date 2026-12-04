# Violin stage handoff (2026-12-04)

Listening page: artifact JMhi6sLs5aYHjyvpdjMVA9 (Owner, first listen 2026-12-04: "Brzmi spójnie" = sounds coherent; v2 adds the Timbral Shaping before/after). Draft PR HFZero/delta-engine#9. Branch `claude/violin-performer-wt` (worktree
`~/DELTA-Agent-Lab/delta-engine-violin`), from the default branch `claude/project-thread-21t01u` at ec0b6fa. Same process as the woodwinds
(docs/BASSOON_HANDOFF.md), with a different model and many more IRCAM parts.

## Model: Samplemodeling Violin Solo (Kontakt), token `SM_Vn_Solo`

- There is no Acoustic Samples / UVI violin on the Mac. The Owner chose Samplemodeling Solo, Chamber & Ensemble Strings v2.0.4, "Violin Solo"
  (Kontakt 8 VST3, samples on Samples_4TB).
- State: taken headless from a copy of the Owner's VEP template `SM_Strings.vep64`, instance `SM_So_Vln1_01`, with `scripts/sm_vep_state.py`
  (VEP stores the raw Kontakt component state; length-prefixed block starting `00000000 01000000 hsin`). Format checked: rebuilding the
  existing cello state from its component bytes gives the identical file. The template has 11 solo violins (Vln1_01..06, Vln2_01..05).
- Controllers are the vendor's (manual p.19-23, `scripts/violin_cc_map.py`): CC11 dynamics and CC1 vibrato match the universal scheme;
  no microphones (composer CC109-113 dropped); CC90-93 are the harmonics controls (CC90 formant shift collides with the scheme's EQ CC88-90:
  do not send those to this part; the script's CC-remapping panels could move them). The template's settings are kept (vib rate 77, vib delay 35,
  dyn-to-pitch 35, release 115, attack detune 35, early reflections 80, dyn mod 35, reverb 0).
- Body (CC100 = host parameter "Ins Body"): 8 steps of 16, `Vln S 1`..`Vln S 7` and `Vln S Sord`. Chosen `Vln S 2` (CC100 24): spectrally closest
  to IRCAM Ordinario (rms distance over 24 log bands 100 Hz-16 kHz, 6.8 dB; S5 7.0, S7 7.2, S1 = template 9.4). Samples of all 8 on the listening page.
- Keyswitches (C1 = 36, manual p.45-46): C1 solo/reset, C#1 poly, D1 detache, D#1 legato-crescendo, E1 tremolo, F1 pizzicato, F#1 col legno,
  G1 harmonics. Velocity 127 latches; two latched articulations must never be on together, so every articulation keyswitch has
  `select.before: 36` (new engine field: the reset keyswitch is pressed first). Spic / Marc / Mart select by CC38 (100 / 20 / 8, reset 64).
  Render-checked through the performer (probe): Det sustains after note-off (bow-change mode), Pizz and CLeg decay, Harm and Trem differ from Ord,
  each switch after a reset.
- Timbral Shaping (2026-12-05): the template's harmonic bars were all zero (CC91-93 inactive). The Owner raised bars 3-9 by eye in the
  Kontakt window (the GUI has no dB scale) and saved Timbral Shaping preset #2; state saved (`SM_Vn_Solo.state.json`, previous
  `SM_Vn_Solo.state.before-ts.json`). Measured (7 pitches G3..C#6, CC11 80, harmonic levels re the fundamental, median): +1.2 / +1.1 / +0.8 / +0.4 /
  -0.3 / -0.1 / -0.1 / +1.2 / +2.5 dB on harmonics 2..10; single-note scatter is about +-1.5 dB (vibrato, dyn mod). The bars form one active group:
  CC91 now works, 127 vs 64 gives +3..+6 dB on harmonics 2..10, 0 vs 64 gives -3..-9 dB (G4 and D5). The IRCAM-model harmonic gap (h2..10 rms)
  moves 4.0 -> 3.9 dB, so the bars mostly make CC91 usable; for a brighter default send CC91 ~80 (+~1.5 dB) rather than redraw the bars.
  The engine's plugin windows are reachable by screen control only from a lab copy of the app with LSUIElement off
  (`run/violin/DeltaEngineLab.app`, bundle id com.delta.enginelab, started with `open -n -a ... --args ...`); the access card needs the Owner at the Mac.

## IRCAM: 21 parts `IR_Vn_*`

- All 21 presets of `04 Violin` come from a copy of the Owner's VEP template `AS_IR2_marzec.vep64` (`scripts/violin_states.py`): reverb / EQ /
  maximizer off, expression CC1, Dynamic 1.0, Part 0 on MIDI channel 1. Classical KS Wheel, Muted KS Wheel; Extended "by String" and menu presets
  (AH, AH tremolo, behind the bridge, col legno battuto / tratto, hit on body, natural-harmonic glissandi, tuning pegs, Bartok pizz, sul pont.,
  sul pont. tremolo, sul tasto); Transitions (chromatic scale, cresc & decresc, ord <-> pressured / sul pont. / sul tasto / tremolo,
  sul pont. <-> sul tasto). Fixed durations 0.5 s / 1 s are layers of Classical (A#0 / B0), not a separate preset.
- Keyswitches from the layer names (C0 = 24): all below the violin's G3, not moved. "by String" presets pick the string by pitch.
- Dynamic 1.0: span CC50 -> 110 is 14.6 dB on IRCAM Ord, 13.4 dB on the model (body S2).
- Levels (`scripts/demo/violin_scan.py`, `scripts/timbre/data/violin_scan.json`, pitches 55..97 step 3): IRCAM Ord minus model 9.8 / 7.8 / 10.9 dB at
  CC 50 / 80 / 110. Every IRCAM technique gets -8 dB, louder ones more (sfz -22, Fixed1 -22.5, Fixed05 -21, Stac -19.5, sfp -17.5).
  Model level varies about +-6 dB with pitch (no per-pitch table yet).
- Ranges (cells within 30 dB of Ord): most 55-94; PizzSecco / AH / ChromScale up to 82, Bartok to 79, ST to 85; the menu presets BB, Pegs,
  NH glissandi only on keys ~61-67, Hit on Body only on a few keys (61).
- Matching EQ IRCAM -> model (`scripts/demo/violin_eq_match.py`, `scripts/timbre/data/violin_eq.json`, offline): low shelf -8.7 dB @250 Hz,
  -3.2 @550, 0 @1.3k, -3.2 @3k, -6.6 @6k, high shelf +7.1 @10k; residual 4.8 -> 1.7 dB rms (180 Hz..13 kHz). IRCAM also has rumble below the
  violin's range (bands < 180 Hz 12-37 dB above the model): a high-pass at ~150 Hz on IRCAM would remove it (not applied).

## Performer `violin_1` (22 parts)

- `performers/violin_1.performer.json`, profiles `profiles/sm_violin_solo.profile.json` and `profiles/ircam_solo2_violin_*.profile.json`,
  generated by `scripts/violin_profiles.py` from the one technique table `scripts/violin_ks.py`. Init: CC11 70, CC1 40.
- Ties go to the earlier part, so Ord, Trem, Pizz, CLeg play on the model; IRCAM Ord / Trem / Pizz / col legno battuto are not reachable by token
  (CLeg on IRCAM = battuto is shadowed too). IRCAM Stac is used for Stac (the model has no Stac technique).
- Tokens from delta-midi technique_notation.json (PR 82): Ord, Leg, Det, Trem, Pizz, PizzBartok, CLeg, Harm, AH, SP, ST, Sord, Spic, Marc, Mart, Stac,
  Trill; D_Set sfz, sfp, cresc, dim, swell; registry Port. PROPOSED (in the profile notes): NonVib, PizzSecco, TrillMaj2, Fixed05, Fixed1, Lead (mute),
  Trtt (col legno tratto), BB, Hit, Pegs, NH_Gliss_* (direction / speed), ChromScale, OrdToPress / PressToOrd, OrdToSP / SPToOrd, OrdToST / STToOrd,
  OrdToTrem / TremToOrd, SPToST / STToSP, Leg_cresc, Poly. technique_notation's engine id map should add col_legno, tremolo, harmonics for the violin.
- Probe (`scripts/performer_probe.py`, 58 techniques, note 72): each technique sounds on exactly its part, 0 dropped frames; parts limited to
  61-67 are silent at 72 as expected.

## Demo

`scripts/demo/setup_violin.sh`, `violin_improv.py` (208 s, 163 notes, 56 techniques; not used: Poly, Port as a token), `violin_mix_variants.py`
(dry / wet x EQ 0 / 50 / 100 / 160 %). Rendered on the Mac: 0 warnings, 0 fallbacks, 0 dropped frames. Elbphilharmonie / Decca, seat `concertmaster`.

## Engine change (commit aa50a8a)

- Performer: up to 32 parts (was 16; note -> part masks are 32-bit); keyswitch `select.before` and `select.velocity` validated. Tests:
  "a keyswitch with select.before presses the reset keyswitch first", "up to 32 parts".

## Engine states (not in the repo)

`delta-engine-m0/run/violin/state`: SM_Vn_Solo (body S2; `.orig.json` = template instance), IR_Vn_* (21). Scratch engine socket `run/violin/t.sock`,
started from this worktree's build. VEP copies in `run/violin/vep` (the originals stay read only).

## Open

By-ear check of the bars (listening page v2), CC91 default; by-ear check of body, trims and EQ; model pizz / col legno / harmonics are ~14 dB quieter than ord; per-pitch gain;
engine EQ module; IRCAM high-pass; RAM of 22 parts (scratch engine RSS 5.4 GB with all 22 parts loaded, acoustics on).
