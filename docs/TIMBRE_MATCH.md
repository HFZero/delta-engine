# Timbre matching: modelled flute -> IRCAM flute (method, feasibility)

Goal: a note from `V_Fl_1` (Acoustic Samples modelled flute, leader) and a note from `IR_Fl_*` (IRCAM Solo Instruments 2)
sound like one instrument at the same register and dynamic, across articulations. Flute first; the tooling is
instrument-agnostic (profile CC numbers come from `LIBRARY_PROFILES.md`).

## Feasibility (checked 2026-12-04)

- Render path: `capture.start {tokens:[...], master:false}` writes the **dry** stereo float32 output of every part,
  sample-aligned with the engine clock; `performer.events.schedule` drives notes, CCs and techniques on that clock. This is
  what `scripts/performer_probe.py` already does. The engine renders in real time (device or `--no-audio` timer clock),
  not faster, so cost = stimulus length. No new engine code is needed.
- Parameters reachable per note, all by CC on channel 1: dynamics CC11, vibrato CC1, mics CC109-112, EQ CC88-90, Air CC20,
  air variation 21, extra air 22, chiffs 23, tongue noise 24, detune/tune-in 25/26, release drift 27, vibrato depth/speed
  28-31, vibrato variation 14, flutter 15, half-valve 16, attack sharpness 17, close-mics volume 18 (`FLUTE_CONTROLS.md`).
  IRCAM: built-in EQ and mic/level params via `instrument.params.list` (to be inspected; not yet looked at).
- Isolation: run on a **scratch engine** (own socket and state dir, only the flute parts loaded, ~1.3 GB). The live engine
  is not restarted or loaded. Wait until the other thread's load measurement finishes, since a render competes for CPU.

## Stimuli (maximum variety)

Registers: 5 pitches across the flute range (about C4, G4, C5, G5, C6, plus B6 if the model reaches it). Dynamics: CC11 at
pp, p, mf, f, ff (IRCAM receives the translated CC1; its sample layers are the reference).

| class | modelled flute | IRCAM reference |
|---|---|---|
| short / percussive | short note (80-150 ms), high attack sharpness (CC17), tongue/chiff (CC23/24) | Stac, KeyC, TongueRam |
| long, sustained, straight | 2.5 s, vibrato 0 | Ord (no vibrato) |
| long with vibrato | CC1 / CC28-31 at 3 depths | Ord (IRCAM's natural vibrato; no control) |
| crescendo / diminuendo | CC11 ramp pp->ff over 3 s (dense CC) | `IR_Fl_Trns` cresc / dim, sfz, swell |
| flutter | CC15 | Flz |
| air / breath | CC20-22 sweep | Aeolian tone where IRCAM has it (`IR_Fl_Ext`) |

Each note is rendered with a 1 s tail and a fixed seed of nothing (round-robin and random vibrato exist, so every cell is
rendered 3 times and averaged).

## Analysis (per note, from the dry captures)

1. Find f0 and onset; take the steady window (sustains) or the first 150 ms (shorts), plus the attack and the release.
2. Level: loudness (RMS, K-weighted) per register and dynamic. The IRCAM level-vs-CC11 curve is the reference
   because it is a real instrument; the modelled flute is brought to it (first by CC11 mapping/closest mic, then by the
   close-mics volume CC18; gain stays 0 dB; no extra gain stage).
3. Timbre features: long-term average spectrum on a harmonic-relative axis (partial amplitudes up to about 20 and the
   residual noise between them), 1/3-octave bands, spectral centroid, noise-to-harmonic ratio, MFCC(13) mean, and the
   attack envelope (rise time, 0-100 ms band energy). Distance = weighted sum, normalised per feature by IRCAM's own
   round-robin spread, so a feature that IRCAM itself varies widely counts little.

## Search (simplest path first)

1. **Mic mix** (CC109-112, plus 113 virtual space where present). Render every mic alone (others at 0), once per
   stimulus. Mics are a linear sum, so the mix is solved offline: non-negative least squares on band powers
   (partial and noise parts separately, weights >= 0, sparse preferred: closest mic dominant, others only when they
   reduce the distance by a clear margin). Verify the winner with one real render. Result may differ per register and
   dynamic, so fit per (register, dynamic) and then fit a smooth rule (single set if the loss is within noise).
2. **Noise and articulation parameters**: Air CC20, air variation, extra air, chiffs, tongue, attack sharpness
   (CC17), half-valve, flutter, vibrato set. Coordinate descent on the real render (small grids, 5 values each), only
   on parameters the loss is sensitive to (one-factor sensitivity sweep decides).
3. **Minimal EQ** only if the residual stays above the noise floor: modelled EQ CC88-90 within about +-6 dB first;
   otherwise nudge the IRCAM built-in EQ (one band, small). No other filters or tools.
4. Re-render the whole set with the chosen settings and compare to the baseline; the loss must fall on held-out notes
   (other pitches, not used for fitting), otherwise the fit is not accepted.

## Output

- `profiles/` patch: the settings as `init` CCs of `flute_1.performer.json` (global) and, if the rule needs it, a small
  per-register/dynamic table, with the baseline vs fitted loss per class in `docs/`.
- A/B set for the Owner: pairs "IRCAM note then modelled note" and the same sequence as one phrase that alternates
  engines, before and after matching, per class (short, long, vibrato, cresc), in a folder with an index. Level matched, no
  acoustics on the dry A/B, plus the same through acoustics.
- Scripts in `scripts/timbre/` (`render.py`, `analyse.py`, `fit.py`); the render step reuses the `performer_probe.py`
  socket code.

## Cost estimate

About 5 registers x 5 dynamics x 6 classes = 150 notes x ~3.5 s x 3 repeats ≈ 26 min of real time per full pass. The mic
step needs 4 mic passes (~1.8 h of rendering if all were full, so use a reduced grid of 3 registers x 3 dynamics first,
~15 min per pass). Parameter descent uses the reduced grid only. Expect a few hours of engine time in total, in the
background, no UI.

## Risks

- Real-time rendering is the bottleneck; keep stimulus sets short and verify only the winners.
- Mics are not perfectly linear (script-level processing, round-robin). Hence the verification render.
- Level/dynamics "natural" curve is judged against IRCAM only at its sample layers; the transitions between layers are
  smooth by interpolation only in the modelled instrument. A/B listening decides.
- Vibrato: IRCAM has none by control, so vibrato matching means choosing the modelled depth/speed that matches IRCAM's
  natural vibrato rate and depth, measured from f0 modulation of the IRCAM Ord sustains.

## Results, stage 1 (2026-12-04, flute, sustained notes, 5 pitches x 4 dynamics, scratch engine)

Scripts: `scripts/timbre/` (`start_scratch.sh`, `plan_base.py`, `render.py`, `analyse.py`, `fit_mics.py`, `fit2.py`; numpy only,
run with the delta-acoustics `.venv`). Data: `delta-engine-m0/run/timbre/r1` (wav + `feat.json`, `fit2.json`).

1. Mics are an exact linear power sum (predicted vs rendered default mix: mean 0.28 dB error). The mic mix can be solved offline.
2. **Level is the big mismatch.** IRCAM is flat across register (about -17 dB at CC1 30, -10 dB at CC1 105, C4..C6). The
   modelled flute at equal CC11 climbs 22 dB from C4 to C6 (pp: -39.7 -> -17.6). With CC11 at 105 and all three mics at 127,
   C4 still lacks about 5 dB at IRCAM ff. So a per-register level compensation is needed (CC11 as a function of pitch, and
   mics up). Mic level 127 on all three gives +11.5 dB at C4 compared to the default mix.
3. **Mic mix barely changes timbre**: shape distance (1/3-octave, level removed) 5.84 dB baseline -> 5.70 dB best mix per
   cell; octave bands 5.33 -> 5.24. The residual is a broad spectral shape difference (modelled: -8..-14 dB around 1.8-2.3 kHz
   at pp, +7 dB near 700 Hz, -8 dB above 7 kHz at ff), which the EQ (CC88-90) can address, not the mics.
4. Script pitfall (fixed in `render.py`): the flute script ignores a CC11 that repeats the previous value, and the note-off
   resets the wind to a default (about -19.7 dB). A CC11 must differ from the last one, then be re-sent after the note-on.

Next stage: EQ (CC88-90) and IRCAM EQ fit on the same data, register level curve (extend wind grid to 127, mics 127), then
air/articulation classes, vibrato, cresc, A/B set.

## Results, stage 2 (2026-12-04, flute, scratch engine; level curve, EQ, classes)

Scripts (all in `scripts/timbre/`, numpy only): `plan_s2.py` `fit_level2.py` `fit_eq.py` (first level/EQ pass), `plan_cal.py` `fit_level3.py` (per-semitone level
calibration), `rule.py` (the fitted rule, data in `data/level3.json`, `data/eq.json`), `plan_s3.py` `plan_s3b.py` `analyse_s3.py` `f0track.py` (classes), `plan_final.py`
`verify*.py` (checks), `plan_ab.py` `setup_acoustics.py` `compose_ab.py` (A/B set). Raw renders: `delta-engine-m0/run/timbre/r7..r14`.
Engine time used: about 55 min of real-time rendering in total; the analysis is seconds. No extra audio tool was used: only CC11, CC109-111, CC88/90, CC15, CC17.

### 1. Level rule (accepted: error falls from 7-15 dB to about 1-2 dB)

- The modelled flute's level is **not smooth in pitch**: at the same CC11 and mics some semitones are 8-10 dB quieter (65, 74, 77, 83) and 78 is about 20 dB louder than 77.
  A rule interpolated between 5 or 9 pitches left 8.5 dB bias at new pitches, so the rule is a table **per semitone C4..C6** (`data/level3.json`, calibration render r10:
  25 pitches x 5 winds x {default mics, all three mics 127}).
- IRCAM target: mean level over the 14 pitches that were rendered with IRCAM, made monotone in CC1 (isotonic): -17.0 / -11.8 / -11.5 / -8.9 dB at CC1 30/55/80/105
  (IRCAM's per-pitch scatter is +-4 dB between layers, fitting it per pitch would fit noise; CC1 55 and 80 are the same level in IRCAM).
- Rule: mics = all three at 127 for C4..G5-ish (default mix 127/0/2 only at C6, where it reaches the target); CC11 = table(pitch, dynamic), linear in dynamic between 30/55/80/105.
  `rule.cc(pitch, d)` returns the CC set. CC11 at C4 cannot reach IRCAM ff (CC1 105 needs about 125, clamped at 127 for the loudest cases).
- Check (render r11, 25 semitones x 3 dynamics, winds between the calibration points): mean |level error| against the target 1.15 dB (max 3.6); against the real IRCAM cell at the
  pitches that have one: 1.9 dB (0.9 dB vs target at the five pitches used in the first fit, 1.1 dB at the others). Level range over C4..C6: model before 19-22 dB, IRCAM 7-11 dB,
  model after 3-5 dB. In the A/B render (6 long cells): level error before 11.3 dB, after 1.8 dB.

### 2. EQ (accepted, small gain)

- Probe (r7): CC88 = low shelf (below about 600 Hz, +-11 dB over 0..127), CC89 = broadband mid/level (+-18 dB, tilts), CC90 = high shelf (above about 1 kHz, +-20 dB). Gains per octave band measured.
- Fit on the octave-band shape (offset removed, bands within 45 dB of IRCAM's peak), limited to +-6 dB: **CC88 = 24, CC90 = 80** (low shelf down, high shelf up), CC89 stays 64. A per-dynamic EQ
  was no better than the global one on held-out pitches. Shape distance with all mics: flat 7.09 dB -> 6.29 dB (fit pitches), 5.98 -> 5.51 dB (other pitches). A free 3-band fit
  (CC88 80, CC89 56, CC90 120) would give 5.6 dB but leaves the +-6 dB limit; not used.
- The IRCAM built-in EQ is **not reachable**: the UVI plugin exposes only "Host Automation 1..n" parameters (2209), no EQ parameter. Not used.

### 3. Net effect on spectral shape (honest trade-off)

Making the level match needs all three mics at 127, and that costs shape: sustained shape distance default mix (CC11 = d) 5.52 dB (fit pitches), 3.99 dB (others) -> with the rule
6.29 / 5.51 dB. In the A/B render (long, 6 cells): 4.07 -> 5.55 dB. So the **level error drops by about 10 dB, the shape error grows by about 1-1.5 dB**; whether that sounds better is for listening.
Ideas not done: mic mix per pitch solved jointly with level (fit2 style, using the r10 mix/all curves and a third mic split), CC89 as a level trim instead of the extra mics (leaves +-6 dB / gain rules).

### 4. Classes

| class | before | after | note |
|---|---|---|---|
| vibrato | IRCAM Ord has no vibrato: f0 modulation 0.8-3 cents, no coherent rate (r1 sustains); model CC1 = 0: 1-2 cents | unchanged, CC1 = 0 | no vibrato matching to do; CC1 / CC28-31 untouched |
| long, straight | level error 11.3 dB | 1.8 dB | see 1 |
| flutter (IRCAM Flz) | CC15 = 64: AM rate 26.1 Hz, depth 0.16, level error 8.5 dB | CC15 = 80: rate 26.5 Hz, depth 0.19 (IRCAM 28.9 Hz, 0.19), level error 3.0 dB | CC15 = 127 overshoots depth (0.28) |
| crescendo (Trns cresc, 3 s) | naive CC11 20->120: envelope error 7.5 dB, span 7.5 dB | linear CC11 ramp from table(pp) to table(f): 3.1 dB, span 4.8 dB (IRCAM 11.8 dB) | the wind responds slowly, so a ramp reaches only part of IRCAM's span; "wide" 15->127 gives span 10 dB but 4.1 dB error |
| diminuendo (Trns dim) | naive 120->20: 11.6 dB, span -11.6 dB | ramp 127 -> table(pp): 2.0 dB, span -7.7 dB (IRCAM -4.6 dB) | |
| short (IRCAM Stac) | CC11 = d: level +10.3 dB too loud, attack-time diff 20 ms | **not resolved**: level +9.1 dB, attack 21 ms | CC17 = 100 gave 12 ms vs 18 ms on r9 but the final set did not repeat it; the modelled short note cannot go as quiet as Stac at low wind (C6 is +12..16 dB); closest-mic variant tested (r12): no better on average |
| air (IRCAM AeolTone) | noise-to-harmonic ratio 29 dB below IRCAM | CC20 = 127 and CC22 = 127: no measurable change | the aeolian tone is not reachable with CC20-22 on a normal note; left at defaults |

Metrics for the A/B cells are in `scripts/timbre/data/ab_metrics.json`.

### 5. A/B set for listening

`delta-engine-m0/run/timbre/ab_stage2/index.html` (169 MB; `/mnt/project-files` was not available in this session). Pairs "IRCAM note, then modelled note" (before / after, dry and
with acoustics: Abbey Road Studio 1, Decca, balance -6/-3/-2, both at the `flute` position) for long, short, flutter, crescendo, diminuendo at MIDI 60 / 72 / 84, plus two 8-note
alternating phrases (mf, p). In pair files the modelled note is RMS-matched to the IRCAM note (gain printed). Whether the match sounds good is for the Owner to judge.

### Not done / next

- Per-pitch mic mix solved together with the level (shape recovery), short-note level, a profile/performer integration of the per-semitone table (`rule.cc`) instead of fixed init CCs.
- Range above C6 and below C4 is not calibrated (the table is clamped to 60..84).
