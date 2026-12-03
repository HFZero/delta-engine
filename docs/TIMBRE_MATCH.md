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
