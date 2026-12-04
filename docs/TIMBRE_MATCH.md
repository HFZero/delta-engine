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

## Stage 4 (2026-12-04): per-note correction of IRCAM Ord towards the modelled flute (offline, proposal for the engine)

Reverse direction to stage 2: the modelled flute stays untouched (CC11 = CC1, default mics, no EQ, i.e. the leader's own dynamics) and the IRCAM part gets a
per-note gain table plus a small EQ. Scripts: `plan_s4.py`, `fit_s4.py`, `compose_s4.py`. Data: `delta-engine-m0/run/timbre/r16` (500 cells: IRCAM Ord, every
semitone C4..C6, CC1 = 20/60/64/68/72/88/92/96/100/127, 2 repeats, dry), model reference r10 (25 semitones x 5 winds). Results: `r16/fit_s4_a{0,0.5,1}.json`, A/B `ab_stage4/`.

Measurements:
- IRCAM has **no round-robin** for these notes (repeat 0 vs 1 differ by 0.0003 dB), so a note-by-note table corrects a deterministic scatter exactly.
- IRCAM level is not monotone in CC1: from the layer border at CC1 64 it **falls 1-2 dB** by CC 88 (mean -10.4 -> -11.5 dB), then rises again to 127 (-6.4). The target is made monotone.
- IRCAM per-note scatter around its own smooth curve: 1.5 dB mean. Register tilt C4->C6 -4..+3 dB, dynamic span CC 20->127 9.8 dB (median over pitches); model: +15..22 dB tilt, 19.5 dB span.
- Spectral shape, model minus IRCAM (octave bands, level removed), consistent over pitches/CC: 400-1600 Hz +3..+5 dB, 1.6-3.2 kHz -4..-7 dB, 3.2-6.4 kHz +2..+3 dB, above 6.4 kHz -5 dB.

Rule: gain G[pitch][CC1] in dB (linear between the 10 CC points, table for 60..84) so that the level hits T = (1-alpha) IRCAM smooth + alpha model natural (model anchored to IRCAM's
mean at CC 60..100, offset K = 9.14 dB), plus **one global EQ**: peak 800 Hz +2.2 dB (Q 0.8), peak 2.2 kHz -4.5 dB (Q 1.0), high shelf 6 kHz +0.6 dB.
alpha = 0 only removes scatter and the sawtooth, 0.5 is the recommended start, 1 reproduces the model fully (needs cuts to -20 dB and boosts to +12 dB).

| alpha | dynamic span CC 20->127 | tilt C4->C6 at CC 60 | gain table range |
|---|---|---|---|
| IRCAM raw | 9.8 dB | -0.9 dB | - |
| 0 | 11.0 | +2.5 | -5.7..+10.6 |
| 0.5 | 15.5 | +10.7 | -14..+11.3 |
| 1 | 20.0 | +18.9 | -20..+12.5 |
| model | 19.5 | +22.1 | - |

EQ is **marginal**: shape distance to the model 4.48 -> 4.09 dB (fit pitches); held-out pitches improve by only 0..0.5 dB; per-CC fits gave erratic gains and did not generalise, so one global
setting is kept. The 4-5 dB floor is per-note partial structure, which three smooth bands cannot change. Level is the real gain of this correction.
The corrected audio hits the target within 0.1-0.5 dB (checked on the A/B files).

Engine proposal (not implemented): on the IRCAM parts of a performer, a gain stage plus a 3-band biquad EQ in the part's insert chain; the engine looks up G[pitch][CC1] at note-on and ramps it with
CC1 (2 ms), the EQ is static. Cost: 3 biquads per part. Note: stage 2's per-semitone CC11 rule for the model becomes unnecessary with this direction (use one or the other).
Open: attenuating headroom (table has boosts up to +11 dB at alpha 0.5; float path is fine, the master limiter decides), keyswitch articulations other than Ord (Stac, Flz, Trns not measured), range above C6.

## Stage 5: attack/release by velocity, vibrato (narrowed to 7 pitches, every major third C4..C6)

Scripts `plan_s5.py`, `fit_s5.py`, `compose_s5.py`; data `delta-engine-m0/run/timbre/r17` (model: 7 pitches x 8 velocities 20..127, dense around 64, x 4 winds), `r18` (vibrato).
- Velocity does shape the model attack: time to within 1 dB of steady falls from ~0.2 s (vel 20) to 0.04-0.07 s (vel 127); peak overshoot rises (0 -> +3..6 dB). Low notes (C4) stay slow (0.2 s) up to vel ~88.
- IRCAM Ord attack: 20-60 ms to -10 dB, 50-100 ms to -1 dB (some notes have slow 0.2-0.6 s layer swells), release to -20 dB in 55-65 ms. The model release is 40-100 ms.
- Envelope distance (dB rms, attack+release): vel 20 = 6.0, 40 = 5.3, 56 = 5.0, 64 = 5.1, 72 = 5.0, 88 = 4.8, 100 = 4.8, 127 = 5.0; per-pitch best 4.4. So 56..127 is flat, soft velocities (<=40) are clearly worse; the per-pitch table (`r17/vel_table.json`) is noisy. vel 64 is a safe normal attack.
- Vibrato: IRCAM Ord has none (f0 modulation 0.6-4 cents, no consistent rate). Model CC1 = 0 gives 1-1.5 cents (matched). Model vibrato rate is fixed ~5.3 Hz at default CC28-31, depth grows with CC1 (25: 2.8, 50: 2.7, 75: 5, 100: 6.3, 127: 8.3 cents), equal across register (no growth/decay with pitch).

### Flute 2 check (C4, G4; p/mf/f; vel 64, CC1 0, close mic only CC109, Virtual Space off)
Token `V_Fl_2` (state `delta-engine-m0/run/timbre/state/V_Fl_2.state.json`, UVI Flute 2 model), data `r19`, A/B `ab_stage6/`, script `compose_s6.py`. Close mic only is 6-15 dB below IRCAM even at CC11 = 127 (C4 mf/f: flute 1 -11 dB, flute 2 -15 dB), level needs output gain. Flute 2 overtone balance at C4 is closer to IRCAM (flat, centroid 2.2 vs IRCAM 1.2-2.9); flute 1 C4 at CC11 127 has partials 3-4 above the fundamental (centroid 4.5). First render had Flute 2 not engaged (identical to flute 1).

## Stage 7 (2026-12-04): loudness of IRCAM extended techniques vs ordinario, model/technique phrases

Scripts `plan_s7.py`, `analyse_s7.py`, `compose_s7.py`; data `delta-engine-m0/run/timbre/r20` (+ `s7.json`), A/B `ab_stage7/`. 10 IRCAM techniques x 5 pitches (C4,G4,C5,G5,C6) x CC1 50/100, plus modelled V_Fl_1 (close mic only, vel 64, CC1 0) at CC11 50/100. K-weighted LUFS (BS.1770, FFT filter), dry.
Literature search: no measured SPL / relative loudness data for flute extended techniques found (only qualitative); so IRCAM samples are the reference. Offsets vs IRCAM Ord (CC1 50 / 100, mean over pitches): Flz -1.6/-0.4, NH -1.1/+1.6, AltF +3.2/+4.2, PlaySing +1.8/+2.7, Aeol -2.8/-1.6, TongueRam -17/-14, Stac -14/-13, KeyC -15/-14, Pizz -23/-21. Aeolian is too loud as shipped; proposed trim -8 dB (estimate, by ear).
Model needs +6..+21 dB (CC11 50) and 0..+6 dB (CC11 100) to reach IRCAM Ord, strongly pitch dependent -> per-semitone table, not a flat output gain. Both sources are digitally silent between notes (no noise bed to match). Wet render needs a per-part gain stage in the engine (none exists).

Stage 7b (2026-12-04, reference recordings, local analysis only): Ferneyhough "Cassandra's Dream Song" (YouTube, Owner-marked click passages): key clicks 0:24-0:32 are ~15-17 dB under the blown swells (400 ms / 50 ms peaks); 5:40-5:48 pianissimo clicks reach -44..-57 dB (50 ms peaks), i.e. a click dynamic range of ~13 dB and soft clicks ~28-30 dB under swell peaks. IRCAM KeyC: velocity has no effect (identical for 20..127); CC1 20/64/127 gives -29.2/-23.3/-18.6 (50 ms peak, C5/G5 mean), span 10.6 dB. Proposal: drive KeyC level only by CC1 over the full range, trim KeyC -2 dB, soft end still ~3-5 dB too loud (pp clicks). Tongue ram not yet measured against a reference. Scripts ref_levels.py, ref_events.py, ref_levels_lib.py.

Stage 7c (2026-12-04): level corrections implemented as performer `level_trim_db` (src/core/Performer.cpp/.h, docs/PERFORMER.md): aeolian -15, key click -2, tongue ram -2, play & sing -4 dB on IR_Fl_Ext (estimates). Not yet in the live engine (needs a restart of the M1 build; scratch engine tested).

## Stage 9 (2026-12-04): improvised phrases with all IRCAM techniques (listening set)

`scripts/demo/flute_improv.py` (179 s, 134 notes) plays one flute performer (V_Fl_1 + IR_Fl_Cls/Ext/Trns) through `performer.events.schedule`:
breath piece (pp with a lot of air noise CC20/CC22, cresc with noise, dim into noise), aeolian and its transitions, arpeggios and fast notes with
different attacks (velocity, CC17, CC23, CC24), a legato line with flautist-style dynamics and vibrato (CC1 after the attack), staccato / sfz / sfp / pizzicato,
trills min2 and maj2, modelled flutter (CC15) and the flutter transitions, harmonic and discoloured fingerings, play & sing, sing unison, multiphonics,
jet whistle, quartertones, tongue ram, key clicks, cresc / swell / dim and the chromatic scale, a coda with a noise crescendo dissolving into aeolian.
- Level plan: all IRCAM techniques carry a global trim -12 dB; the model plays on its close mic only (CC109) and gets its wind from the stage 2 per-semitone
  table (`target(p, d) - 12`, `levels_mix`), no mic mix, no EQ. Dynamics are raw part CCs (model CC11, IRCAM CC1), not the composer CC11.
- Key clicks: -4.5 dB re Ord (was -2). Techniques that have no registry token (multiphonics, jet whistle -2, quartertones, sing unison -4, aeolian+ordinario -3,
  ord/aeol/flz transitions, chromatic, trill maj2) ran on a scratch copy of the definition (`run/timbre/demo/build_perf.py`), not in `performers/`; trims are estimates.
  Keyswitch map from the layer names (C1 = 36): Ext 36 aeol&ord, 37 aeol, 38 quartertones, 39 NH, 40 AltF, 41 play&sing, 42 sing unison, 43 multiphonics, 44 jet, 45 key click,
  46 tongue ram; Trns 36 ord, 37 ord>aeol, 38 aeol>ord, 39 ord>flz, 40 flz>ord, 41 cresc, 42 swell, 43 dim, 44 chromatic; Cls 41 trill maj2, 43 0.5 s, 44 1 s.
- Pitfall: the engine FIFO holds 8192 events. Scheduling the whole piece at once (9046 events) silently dropped the tail (stuck note, silent last notes);
  the script now feeds 20 s ahead. A killed render leaves queued events in the engine: restart the scratch engine (`scripts/demo/setup_scratch.sh`).
- Wet: scratch engine, Elbphilharmonie, Decca, compose, balance -6/-3/-2, V_Fl_1 at x 19.0 y 21.4 z 1.6 (about 5 m behind the tree; the default soloist_front is 1.2 m in front of it).
- Export: `export.py` (dry = sum of the part captures, wet = master, same LUFS). Listening artifact: https://claude.ai/artifact/FuS8XH4h9zqeCt8Xtvd3b5

## Stage 10 (2026-12-04): chromatic scale of IRCAM reproduced on the modelled flute
IRCAM `Chrom` (Trns KS 44) at pitch 67, CC1 72: ascending chromatic scale G4..G6, 25 notes in about 3 s (about 0.105 s per note), legato, level rising from -45 to -23 dB, last note decays from 3.9 s; note pitches deviate -13..+30 cents.
`scripts/demo/chrom_capture.py`, `chrom_analyse.py` (f0 segmentation, level envelope), `chrom_model.py` (closed loop: Leg notes, CC11 50 Hz lane from the stage 2 mix level table, per-note time correction), `chrom_compare.py` (A/B, spectra).
Result (4 iterations): note starts within 0-3 ms, level error mean 2.3 dB (it0 6.7 dB). Model settings untouched (neutral V_BASE, close mic only, no EQ).
Timbre (model minus IRCAM, mean over notes): 0-1 kHz +0.2 dB, 1-3 kHz -4.7, 3-6 kHz -10.5, 6-12 kHz -8.0, 12-20 kHz +9.7 (relative band shares); spectral centroid ratio 0.83. Not corrected (Owner: no EQ). Detuning not reproduced.

## Stage 11 (2026-12-04): air controls and a global matching EQ (IRCAM -> model)
- Air on the chromatic scale (closed-loop level, only CC changed): CC20 127, CC22 127, CC21, close vs far mics change 3-12 kHz by at most 1-3 dB; far mics (CC110/111) are worse (3-6 kHz -12..-13 dB re IRCAM, base -10.8). The model's air controls do not add the hiss in fast legato notes.
- Global matching EQ (`scripts/demo/eq_plan.py`, `eq_match.py`, `eq_apply.py`): 10 pitches (60..91) x 3 dynamics, IRCAM Ord vs model, 1/3-octave band shares, mean over notes; 6-section biquad fit (150 low shelf +4.3, 500 +3.3, 1500 +0.5, 4000 +2.7, 8000 -5.2, 12000 high shelf +4.0 dB), bands above 13 kHz excluded. RMS spectral error 3.2 -> 2.1 dB. Chromatic scale: 6-12 kHz -8.4 -> -3.0 dB, 3-6 kHz only -10.8 -> -9.6 dB. Per-pitch differences reach +-10 dB, so a global EQ cannot catch them.
- The engine has no EQ stage for IRCAM parts (UVI parameters not reachable): applying it live needs an engine insert/biquad per part; demo applied offline (zero phase). Listening: artifact BQxAtK61hfBsr2ifKo3eub.
