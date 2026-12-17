# Viola stage handoff (2026-12-05)

Listening page: artifact FJjyGo3mejv3qYsPqbK4Xy (https://claude.ai/artifact/FJjyGo3mejv3qYsPqbK4Xy, private to the Owner).
Dry / wet (Elbphilharmonie, Decca) x matching EQ 0 / 50 / 100 / 160 %, section markers, levels and open listening points.
Not yet heard by the Owner (merged on his word without a listening).

Branch `claude/viola-performer-wt` (worktree `~/DELTA-Agent-Lab/delta-engine-viola`), from the default branch `claude/project-thread-21t01u`
at 7da2c98 (violin merged). Same process as the violin (docs/VIOLIN_HANDOFF.md); no engine change in this stage. The Owner asked to merge
after the viola without waiting for a listening ("Po altówce scalaj i wypychaj"); Timbral Shaping is left for a later session with the Owner.

## Model: Samplemodeling Viola Solo (Kontakt), token `SM_Va_Solo`

- Samplemodeling Solo, Chamber & Ensemble Strings v2.0.4, "Viola Solo" (Kontakt 8 VST3). State taken headless from a copy of the Owner's VEP
  template `SM_Strings.vep64`, instance `SM_So_Vla_01` (the template has four solo violas, Vla_01..04), with `scripts/sm_vep_state.py`.
  Same script and controllers as the violin (`scripts/violin_cc_map.py`): CC11 dynamics, CC1 vibrato, no microphones, CC90-93 harmonics
  (do not send the scheme's EQ CC88-90). The template's script settings are kept (it differs from the violin instance in a few values, e.g.
  early reflections 0).
- Body (CC100 = host parameter 36 "Ins Body", 8 steps: `Vla S 1`..`Vla S 7`, `Vla S Sord`): chosen `Vla S 5` (value 0.567, CC100 72), closest
  to IRCAM Classical Ordinario by the violin's method (`scripts/demo/viola_body.py`: pitches 48..84 step 6, CC 80, 24 log bands 100 Hz..16 kHz,
  rms band distance): S5 5.21, S4 5.22, S2 5.23, S6 5.44, S1 (template) 5.75, S3 6.28, S7 6.76, Sord 8.18 dB. S5 / S4 / S2 are a tie by
  measurement: worth a by-ear choice. Setting the parameter by `text` did not work (it landed on Sord); by `value` it did.
- Keyswitches as on the violin (C1 = 36 reset / solo, D1 Det, D#1 Leg_cresc, E1 Trem, F1 Pizz, F#1 CLeg, G1 Harm, C#1 Poly; velocity 127,
  `select.before: 36`); Spic / Marc / Mart by CC38. All below the viola's C3 = 48. Checked through the performer by the probe (below).
- Timbral Shaping: not done (Owner: tomorrow). The template's harmonic bars are presumably zero as on the violin (CC91-93 inactive);
  the violin needed the Owner's hand in the Kontakt window (lab app `DeltaEngineLab.app`, see the violin handoff). A viola lab app copy
  exists (`delta-engine-m0/run/viola/DeltaEngineLab.app`, re-signed ad hoc), but started with `open` it hung in `acoustics.enable`: its
  new signature has no macOS permission for ~/Documents (where delta-acoustics lives), so `fopen` of the hall preset waits on a privacy
  prompt nobody answered. For the renders the engine runs from the build binary started from the shell. For Timbral Shaping: start the
  lab app with the Owner at the Mac (answer the Documents prompt once), or point `--acoustics-dir` outside ~/Documents.

## IRCAM: 23 parts `IR_Va_*`

- All 23 presets of `03 Viola` from a copy of `AS_IR2_marzec.vep64` (`scripts/viola_states.py`, which prints each preset's layer names):
  Classical KS Wheel, Muted KS Wheel; Extended: artificial harmonic (+ tremolo) by string, behind the bridge, behind the fingerboard (new
  against the violin), col legno battuto / tratto, hit on body, natural-harmonic glissandi, on the tuning pegs, Bartok pizz, sul pont.
  (+ tremolo), sul tasto (+ tremolo, new against the violin); Transitions: chromatic scale, cresc & decresc, ord <-> pressured / sul pont. /
  sul tasto / tremolo, sul pont. <-> sul tasto. Reverb / EQ / maximizer off, expression CC1, Dynamic 1.0, Part 0 on MIDI channel 1.
- Keyswitches from the layer names (C0 = 24): Classical C0..B0 = 24..35, Muted C0..F0 = 24..29 (order differs from the violin: mute ord /
  non vib / trem first, lead mute after), natural-harmonic glissandi C1..F1 = 36..41, all Transitions C1 / C#1 = 36 / 37 (the violin's
  Pressured and Tremolo presets use C0 / C#0). Highest keyswitch 41 < 48: nothing moved. The Ord & Tremolo preset names both layers
  "Ordinario to Tremolo"; C#1 is mapped to TremToOrd (unverified by ear).
- Levels (`scripts/demo/viola_scan.py`, `scripts/timbre/data/viola_scan.json`, pitches 48..90 step 3): IRCAM Ord minus model (body S5)
  9.9 / 6.8 / 8.8 dB at CC 50 / 80 / 110. Rule as on the violin: every IRCAM technique gets -7 dB (from the CC 80 gap), louder ones more
  (Fixed1 -21, sfz -18.5, Stac -17.5, Fixed05 -16, sfp -13, lead mute -15..-20; full table in `performers/viola_1.performer.json`).
- Ranges (cells within 30 dB of Ord): most 48-90; PizzSecco / AH / AH_Trem / ChromScale up to 81, Bartok and con sordino to 84, SP / ST
  (+ tremolo) to 87; lead mute only from 63 up; BB, BF, Pegs only on keys ~60-66, Hit 60-63, natural-harmonic glissandi only 48-54.
  Col legno tratto is ~24 dB below Ord, col legno battuto ~14 dB, cresc ~19 dB (gesture starts from nothing; measured window 0.3-1.3 s).
- Matching EQ IRCAM -> model (`scripts/demo/viola_eq_match.py`, `scripts/timbre/data/viola_eq.json`, fitted 120 Hz..13 kHz): low shelf
  -2.5 dB @200 Hz, -1.9 @550, +2.2 @1.3k, -5.3 @3k, +3.4 @6k, high shelf +2.1 @10k; residual 2.6 -> 1.8 dB rms in 120 Hz..13 kHz
  (the two are much closer than on the violin). IRCAM again has rumble below the range (bands < 100 Hz 7-23 dB above the model).

## Performer `viola_1` (24 parts)

- `performers/viola_1.performer.json`, profiles `profiles/sm_viola_solo.profile.json`, `profiles/ircam_solo2_viola_*.profile.json`,
  generated by `scripts/viola_profiles.py` from `scripts/viola_ks.py`. Init CC11 70, CC1 40. Ties go to the earlier part (model): Ord, Trem,
  Pizz, CLeg play on the model, as on the violin.
- Tokens as on the violin; new: `BF` (behind the fingerboard, PROPOSED), `ST_Trem` (sul tasto tremolo). PROPOSED tokens are marked in the
  profile notes (same list as the violin plus BF).
- Probe (`scripts/performer_probe.py`, 60 techniques, note 72; output `delta-engine-m0/run/viola/probe.txt`): every technique routes
  exactly to its part, 0 dropped frames; BB, BF, Hit, Pegs and the glissandi are silent at 72 as their ranges say.

## Demo

`scripts/demo/setup_viola.sh` (Elbphilharmonie / Decca, seat `violas`), `viola_improv.py` (the violin demo's writing a fifth lower; the
range-limited effects on their keys; 216 s, 166 notes, 58 techniques; not used: Poly, Port as a token), `viola_mix_variants.py`
(dry / wet x EQ 0 / 50 / 100 / 160 %, -20 LUFS). Files: `run/viola/demo/{dry,wet}_{orig,soft,current,strong}.mp3` in this worktree
(not committed). Rendered on the Mac 2026-12-05 (model and IRCAM passes): 0 warnings, 0 fallbacks, 0 dropped frames.
Build: no warnings, all tests pass.

## Engine states (not in the repo)

`delta-engine-m0/run/viola/state`: SM_Va_Solo (body S5; `.orig.json` = template instance), IR_Va_* (23). Scratch engine socket
`run/viola/t.sock` (this worktree's build binary, log `run/viola/engine.log`). VEP copies in `run/viola/vep` (originals read only).

## Open

Timbral Shaping bars with the Owner; by-ear check of body (S5 / S4 / S2 tie), trims and EQ; per-pitch gain; IRCAM high-pass; engine EQ module;
RAM of 24 parts.
