# Timbre matching: IRCAM dynamic layers and layer-based level targets (2026-12-04)

Measurement (`run/timbre/r15`, IR_Fl_Cls Ord, MIDI 60/72/84, CC1 0..127 step 8; analysis window 0.5-2.3 s): IRCAM's level and timbre are not a smooth function of CC1.
Level is a sawtooth (MIDI 72: -19.0 dB at CC1 0, -8.7 dB at 64, -13.5 dB at 88, -6.3 dB at 127) and the spectral centroid steps with it
(MIDI 60: about 294 -> 500 -> 780 Hz; MIDI 72: 590 -> 770 -> 1130 Hz). Layer boundaries lie near CC1 64-72 and 88-96. At MIDI 84 the centroid stays near 1.14-1.2 kHz and mostly the level changes.

Consequence: the stage-2 targets at CC1 30/55/80/105 fell on different parts of the sawtooth. New targets: mean IRCAM level over the three pitches at CC1 **24 / 64 / 96 / 127**
= -16.8 / -10.9 / -10.9 / -5.6 dB (monotone-pooled; 64 and 96 pool to one value). `scripts/timbre/data/level4.json` is the per-semitone table for these dynamics
(`DYN=24,64,96,127 fit_level3.py <r10 feat> <r15 feat> out.json`; use with `TIMBRE_LEVEL=level4.json`, `plan_layers.py`). The stage-2 table (`level3.json`) stays the default.

Check (`run/timbre/rlayers`, modelled flute with the rule, 25 semitones x 4 dynamics): mean |error| vs the targets 1.32 dB (max 11.1 dB at the quietest dynamic where the wind floor is reached);
vs real IRCAM cells at 60/72/84: 2.23 dB (IRCAM's own spread around its target there: 0.97 dB). Level range over C4..C6 per dynamic: 12.6 / 5.2 / 5.2 / 6.2 dB.
The model's dynamic curve is still smooth; it does not reproduce the layer steps in timbre, only matches level at four points.
